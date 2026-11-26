#!/usr/bin/env python3
"""Interactive dualboot installer for a POCO X6 Pro with compatible Recovery."""
import argparse
import gzip
import hashlib
import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path
import importlib.util

ROOT = Path(__file__).resolve().parent
SELECTOR = ROOT / "selector"
BLOCK = 4096
BOOT_BYTES = 64 << 20
CHUNK = 4 << 20
GPT_ORDER = ("backup-table", "backup-header", "primary-table", "primary-header")

spec = importlib.util.spec_from_file_location("protected_layout", SELECTOR / "prepare-protected-layout.py")
gpt = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gpt)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def input_path(value):
    value = value.strip()
    require(bool(value), "Falta la ruta.")
    if value[0] in ("'", '"') or "\\ " in value:
        parts = shlex.split(value)
        require(len(parts) == 1, "Introduce una única ruta.")
        value = parts[0]
    return Path(value).expanduser()


def ask_path(label):
    return input_path(input(f"{label}\n> ")).resolve()


def read_json(path):
    return json.loads(path.read_text())


def save_json(path, content):
    temp = path.with_suffix(".tmp")
    temp.write_text(json.dumps(content, indent=2) + "\n")
    temp.replace(path)


def open_image(path):
    return gzip.open(path, "rb") if path.suffix == ".gz" else path.open("rb")


def measure(path, expected=None, hfs=False):
    sha = hashlib.sha256()
    size = 0
    with open_image(path) as image:
        while chunk := image.read(CHUNK):
            if hfs and size == 0:
                require(chunk[1024:1026] in (b"H+", b"HX"), "Data debe ser una imagen HFS+.")
            size += len(chunk)
            require(expected is None or size <= expected, f"Imagen demasiado grande: {path.name}")
            sha.update(chunk)
    require(size > 0 and (expected is None or size == expected), f"Tamaño incorrecto: {path.name}")
    return sha.hexdigest(), size


def validate_ranges(stage, capacity):
    pairs = [
        (stage["boot_offset_bytes"], stage["size"]),
        (stage["system_offset_bytes"], stage["system_size_bytes"]),
        (stage["data_offset_bytes"], stage["data_size_bytes"]),
    ]
    end = BLOCK
    for offset, size in pairs:
        require(end <= offset and size > 0 and offset % BLOCK == size % BLOCK == 0
                and offset + size <= capacity, "Rangos de iOS inválidos o superpuestos.")
        end = offset + size
    require(stage["data_marker_offset_bytes"] == end - BLOCK, "Marcador de Data fuera de su sector final.")
    return pairs


def boot_content(path):
    require(path.stat().st_size == BOOT_BYTES, "boot debe medir 64 MiB.")
    with path.open("rb") as image:
        header = image.read(BLOCK)
        kernel, ramdisk = struct.unpack_from("<II", header, 8)
        end = BLOCK + kernel
        require(header[:8] == b"ANDROID!" and struct.unpack_from("<I", header, 40)[0] == 4
                and not ramdisk and 0 < kernel and end <= BOOT_BYTES - BLOCK,
                "Se requiere una imagen boot v4 compatible.")
        contents = image.read(kernel)
        image.seek(-64, os.SEEK_END)
        footer = image.read(64)
    signed = footer[:4] == b"AVBf"
    if signed:
        _, major, _, original, offset, size = struct.unpack_from(">4sIIQQQ", footer)
        require(major == 1 and end <= original <= offset and size > 0
                and offset + size <= BOOT_BYTES - 64, "Pie AVB fuera de rango o imagen truncada.")
    return header, contents, signed


class Recovery:
    def __init__(self, serial):
        self.adb = [os.environ.get("ADB", "adb"), "-s", serial]

    def run(self, *args, timeout=45):
        return subprocess.check_output([*self.adb, *args], timeout=timeout)

    def shell(self, command, timeout=45):
        return self.run("shell", "-T", command, timeout=timeout).decode().strip()

    def node(self, name):
        require(name in ("userdata", "hakios16", "boot_b"), "Partición desconocida.")
        target = self.shell(f"readlink -f /dev/block/by-name/{name}")
        require(re.fullmatch(r"/dev/block/sd[a-z]+[0-9]+", target), f"Nodo inválido para {name}.")
        require(self.shell(f"test -b {target} && echo yes") == "yes", f"Falta la partición {name}.")
        return target

    def identify(self):
        require(self.run("get-state").strip() == b"recovery", "El dispositivo debe estar en Recovery.")
        require(self.shell("getprop ro.product.device") == "duchamp", "Se requiere POCO X6 Pro (duchamp).")
        require(self.shell("id -u") == "0", "Recovery debe ofrecer ADB con permisos de root.")
        self.userdata = self.node("userdata")
        self.disk = self.userdata.rstrip("0123456789")
        block_dir = f"/sys/class/block/{Path(self.disk).name}"
        require(int(self.shell(f"cat {block_dir}/queue/logical_block_size")) == BLOCK,
                "Solo se admite UFS con sectores lógicos de 4096 bytes.")
        self.blocks = int(self.shell(f"blockdev --getsize64 {self.disk}")) // BLOCK

    def read(self, node, offset, length):
        require(offset % BLOCK == length % BLOCK == 0, "Lectura desalineada.")
        data = self.run("exec-out", f"dd if={node} bs={BLOCK} skip={offset//BLOCK} count={length//BLOCK} 2>/dev/null")
        require(len(data) == length, "Lectura incompleta desde Recovery.")
        return data

    def snapshot(self):
        primary = self.read(self.disk, BLOCK, BLOCK)
        backup = self.read(self.disk, (self.blocks - 1) * BLOCK, BLOCK)
        first, last = gpt.parse_header(primary), gpt.parse_header(backup)
        require(first[:2] == (1, self.blocks - 1) and last[:2] == (self.blocks - 1, 1),
                "Cabeceras GPT en posiciones inesperadas.")
        result = {"primary-header": primary, "backup-header": backup}
        for name, header in (("primary-table", first), ("backup-table", last)):
            lba, count, entry, crc = header[5:]
            size = count * entry
            require(0 < size <= 1 << 20 and 0 < lba < self.blocks, "Tabla GPT fuera de rango.")
            blob = self.read(self.disk, lba * BLOCK, ((size + BLOCK - 1) // BLOCK) * BLOCK)
            require(zlib.crc32(blob[:size]) == crc, "CRC de tabla GPT incorrecto.")
            result[name] = blob
        return result

    def unmount_data(self):
        self.shell("sync; twrp unmount /data; twrp unmount /metadata; true")
        self.check_unmounted(self.userdata, data=True)

    def check_unmounted(self, node, data=False):
        label = Path(node).name
        device = self.shell(f"cat /sys/class/block/{label}/dev")
        mounts = self.shell("cat /proc/self/mountinfo").splitlines()
        mountpoints = {"/data", "/sdcard", "/metadata"} if data else set()
        require(not any(row.split()[2] == device or row.split()[4] in mountpoints
                        for row in mounts), f"Hay sistemas de archivos montados en {label}.")
        require(not self.shell(f"ls -A /sys/class/block/{label}/holders"),
                f"{label} tiene usuarios de bloques activos.")

    def range_sha(self, node, offset, size):
        require(offset % BLOCK == size % BLOCK == 0, "Rango de verificación desalineado.")
        line = self.shell(f"set -o pipefail; dd if={node} bs=4M iflag=skip_bytes,count_bytes "
                          f"skip={offset} count={size} status=none | sha256sum", timeout=7200)
        digest = line.split()[0]
        require(re.fullmatch(r"[0-9a-f]{64}", digest), "SHA-256 de Recovery inválido.")
        return digest

    def write(self, path, node, offset, size, digest):
        require(offset % BLOCK == size % BLOCK == 0, "Escritura desalineada.")
        require(0 <= offset < offset + size <= int(self.shell(f"blockdev --getsize64 {node}")),
                "Escritura fuera de la partición.")
        print(f"Escribiendo {path.name} y leyendo SHA-256…", flush=True)
        command = (f"dd of={node} bs=4M iflag=count_bytes count={size} "
                   f"oflag=seek_bytes seek={offset} conv=notrunc,fsync")
        incoming = hashlib.sha256()
        with open_image(path) as source, subprocess.Popen(
            [*self.adb, "shell", "-T", command], stdin=subprocess.PIPE
        ) as process:
            try:
                left = size
                while left:
                    chunk = source.read(min(CHUNK, left))
                    require(bool(chunk), f"Imagen incompleta: {path.name}")
                    incoming.update(chunk)
                    written = process.stdin.write(chunk)
                    require(written == len(chunk), "Escritura incompleta por USB.")
                    left -= len(chunk)
                require(not source.read(1) and incoming.hexdigest() == digest,
                        f"La imagen cambió: {path.name}")
                process.stdin.close()
                require(process.wait(timeout=120) == 0, "Falló ADB al escribir.")
            except BaseException:
                process.kill()
                raise
        require(self.range_sha(node, offset, size) == digest, f"Falló la lectura de {path.name}.")


def gpt_files(folder):
    return {name: (folder / (name + ".bin")).read_bytes() for name in GPT_ORDER}


def snapshot_and_plan(device, work):
    device.identify()
    origin = work / "gpt-original"
    require(not origin.exists(), "Ya hay respaldo GPT en esta carpeta. Utiliza una carpeta nueva.")
    data = device.snapshot()
    mbr = device.read(device.disk, 0, BLOCK)
    origin.mkdir()
    for name, blob in {**data, "mbr": mbr}.items():
        (origin / (name + ".bin")).write_bytes(blob)
    proposal = work / "gpt-propuesto"
    subprocess.run([sys.executable, str(SELECTOR / "prepare-protected-layout.py"),
                    str(origin), str(proposal)], check=True)


def build_images(work):
    boot = ask_path("Arrastra el paquete de arranque de iOS 16 (bin).")
    system = ask_path("Arrastra el System APFS de iOS 16.")
    data = ask_path("Arrastra el Data HFS+ de iOS 16 (raw o .gz).")
    stock_a = ask_path("Arrastra el boot_a stock de 64 MiB usado como plantilla.")
    stock_b = ask_path("Arrastra el boot_b original de 64 MiB de tu ROM del slot B.")
    sprite = ask_path("Arrastra tu sprite RGBA de 448 × 236.")
    check = input("SHA-256 de boot_b original obtenido de una copia o fuente de confianza\n> ").strip().lower()
    require(measure(stock_b, BOOT_BYTES)[0] == check, "El SHA-256 de boot_b original no coincide.")
    _, _, signed = boot_content(stock_b)
    images = work / "imagenes"
    stage_dir = work / "ios16-stage"
    subprocess.run([sys.executable, str(SELECTOR / "prepare-ios16-volume.py"),
                    str(work / "gpt-propuesto/layout.json"), str(boot), str(system), str(stage_dir)],
                   check=True)
    stage = read_json(stage_dir / "ios16-selector-stage.json")
    capacity = (stage["partition_last_lba"] - stage["partition_first_lba"] + 1) * BLOCK
    validate_ranges(stage, capacity)
    print("Verificando por completo System y Data. Data puede tardar varios minutos.", flush=True)
    system_sha, _ = measure(system, stage["system_size_bytes"])
    data_sha, _ = measure(data, stage["data_size_bytes"], hfs=True)
    env = {**os.environ, "IPOCOS_WORKSPACE": str(ROOT), "IPOCOS_STAGE_DIR": str(stage_dir),
           "IPOCOS_STOCK_BOOT": str(stock_a), "IPOCOS_SPRITE": str(sprite),
           "IPOCOS_OUTPUT_DIR": str(images)}
    subprocess.run([sys.executable, str(SELECTOR / "build-splash.py"), "--slot-a"], env=env, check=True)
    template = read_json(images / "ipocos-paced-hashes.json")["boot_a"]
    dest = images / "boot_b-candidato.img"
    subprocess.run([sys.executable, str(SELECTOR / "patch-boot.py"), str(stock_b),
                    template["path"], str(dest), "--stock-sha256", check,
                    "--template-sha256", template["sha256"], "--target-slot", "b"], check=True)
    save_json(work / "inputs.json", {
        "system": str(system), "system_sha": system_sha, "data": str(data), "data_sha": data_sha,
        "stock_b_sha": check, "avb_required": signed, "stage_sha": stage["sha256"],
        "candidate": str(dest), "candidate_sha": measure(dest, BOOT_BYTES)[0],
    })
    print(f"Candidato boot_b: {dest}")
    if signed:
        print("Firma el candidato con la cadena AVB legítima de tu ROM y comprueba la firma antes de instalar.")


def prepared(work):
    layout = load_layout(work)
    inputs = read_json(work / "inputs.json")
    stage_path = work / "ios16-stage"
    stage = read_json(stage_path / "ios16-selector-stage.json")
    part = layout["ios"]
    require(stage["partition"] == "hakios16" and stage["partition_first_lba"] == part["first_lba"]
            and stage["partition_last_lba"] == part["last_lba"], "El mapa de iOS no corresponde al GPT.")
    ranges = validate_ranges(stage, part["bytes"])
    payload = stage_path / "ios16-protected.bin"
    marker = stage_path / "ios16-data-marker.bin"
    require(measure(payload, stage["size"])[0] == stage["sha256"] == inputs["stage_sha"],
            "Cambió el paquete usado para construir el selector.")
    rows = [(payload, *ranges[0], stage["sha256"]),
            (Path(inputs["system"]), *ranges[1], inputs["system_sha"]),
            (Path(inputs["data"]), *ranges[2], inputs["data_sha"]),
            (marker, stage["data_marker_offset_bytes"], BLOCK, measure(marker, BLOCK)[0])]
    return layout, inputs, rows


def select_boot(work):
    inputs = read_json(work / "inputs.json")
    candidate = Path(inputs["candidate"])
    require(measure(candidate, BOOT_BYTES)[0] == inputs["candidate_sha"], "Cambió el boot_b candidato.")
    record = work / "boot-b-final.json"
    previous = read_json(record) if record.is_file() else None
    if previous:
        final = Path(previous["path"])
    elif inputs["avb_required"]:
        final = ask_path("Arrastra el boot_b final firmado y verifica antes su firma con la clave pública de tu ROM.")
    else:
        final = candidate
    candidate_header, candidate_kernel, _ = boot_content(candidate)
    final_header, final_kernel, signed = boot_content(final)
    require(final_header == candidate_header and final_kernel == candidate_kernel,
            "El boot_b final difiere del selector compilado.")
    require(not inputs["avb_required"] or signed, "Tu ROM requiere una imagen AVB firmada.")
    digest = measure(final, BOOT_BYTES)[0]
    if previous:
        require(digest == previous["sha256"], "Cambió el boot_b final desde el preflight.")
    else:
        if signed:
            key = ask_path("Arrastra el PEM con la clave pública de verificación AVB de tu ROM.")
            avbtool = os.environ.get("AVBTOOL") or shutil.which("avbtool")
            require(avbtool, "Instala avbtool o indica la ruta con AVBTOOL.")
            command = [sys.executable, avbtool] if avbtool.endswith(".py") else [avbtool]
            with tempfile.TemporaryDirectory(prefix="ipocos-avb-") as temp:
                named = Path(temp) / "boot.img"
                shutil.copyfile(final, named)
                subprocess.run([*command, "verify_image", "--image", str(named), "--key", str(key)], check=True)
        save_json(record, {"path": str(final), "sha256": digest})
    return final, digest


def confirm(phrase):
    require(input(f"Escribe {phrase} para continuar\n> ") == phrase, "Operación cancelada.")


def check_plan(device, work, folder):
    device.identify()
    require(device.snapshot() == gpt_files(work / folder), "El GPT del teléfono no coincide con la sesión.")


def load_layout(work):
    proposal = work / "gpt-propuesto"
    expected, table, primary, backup = gpt.prepare(work / "gpt-original")
    require(read_json(proposal / "layout.json") == expected and gpt_files(proposal) == {
        "backup-table": table, "primary-table": table, "primary-header": primary, "backup-header": backup,
    }, "La propuesta cambió desde su creación.")
    return expected


def change_gpt(device, work, restore=False):
    original = work / "gpt-original"
    proposal = work / "gpt-propuesto"
    layout, inputs, _ = prepared(work)
    require(not (work / "formato-iniciado").exists(),
            "El formato ya se inició. Restaurar solo GPT ya no recupera el Android original.")
    start, target = (proposal, original) if restore else (original, proposal)
    check_plan(device, work, start.name)
    if not restore:
        require(device.shell("command -v twrp") != "", "Se requiere Recovery con CLI twrp.")
        boot_node = device.node("boot_b")
        require(int(device.shell(f"blockdev --getsize64 {boot_node}")) == BOOT_BYTES
                and device.range_sha(boot_node, 0, BOOT_BYTES) == inputs["stock_b_sha"],
                "El boot_b actual debe coincidir con la copia original de tu ROM.")
        select_boot(work)
        print("Este cambio reduce Android a la mitad. El flujo de instalación limpia borra Android.")
        print("Guarda antes tus datos Android y conserva acceso independiente a Recovery.")
    confirm("RESTAURAR GPT" if restore else "APLICAR GPT Y BORRAR ANDROID")
    device.unmount_data()

    def write_copy(folder, name):
        path = folder / (name + ".bin")
        digest, size = measure(path)
        device.write(path, device.disk, layout[name.replace("-", "_") + "_lba"] * BLOCK, size, digest)

    try:
        for name in GPT_ORDER:
            write_copy(target, name)
        require(device.snapshot() == gpt_files(target), "Verificación de GPT fallida.")
    except (Exception, KeyboardInterrupt):
        print("La escritura falló. Intentando restaurar las dos tablas anteriores.", file=sys.stderr)
        try:
            for name in GPT_ORDER:
                write_copy(start, name)
            require(device.snapshot() == gpt_files(start), "La restauración de GPT requiere revisión.")
        except Exception as error:
            raise RuntimeError(f"GPT en estado incierto. Conserva los respaldos y no reinicies: {error}") from error
        raise
    print("Ambas copias GPT verificadas. Reiniciando a Recovery para releer el disco.")
    device.run("reboot", "recovery")


def target_nodes(device, work, layout):
    check_plan(device, work, "gpt-propuesto")
    result = {}
    for key in ("android", "ios"):
        part = layout[key]
        node = device.node(part["name"])
        start = int(device.shell(f"cat /sys/class/block/{Path(node).name}/start")) * 512
        size = int(device.shell(f"blockdev --getsize64 {node}"))
        require(node.rstrip("0123456789") == device.disk and start == part["first_lba"] * BLOCK
                and size == part["bytes"], "Recovery aún no ve los límites nuevos. Reinicia Recovery.")
        result[key] = node
    return result


def check_f2fs(device, node, capacity):
    blob = device.read(node, 0, 2 * BLOCK)
    for start in (1024, 5120):
        magic = struct.unpack_from("<I", blob, start)[0]
        shift = struct.unpack_from("<I", blob, start + 16)[0]
        blocks = struct.unpack_from("<Q", blob, start + 36)[0]
        require(magic == 0xf2f52010 and shift == 12 and 0 < blocks << shift <= capacity,
                "La geometría F2FS excede el nuevo límite o el formato falló.")


def format_android(device, work):
    layout, _, _ = prepared(work)
    nodes = target_nodes(device, work, layout)
    require(not (work / "android-formateado").exists(), "Android ya se formateó en esta sesión.")
    fstab = device.shell("cat /etc/recovery.fstab")
    require("hakios16" not in fstab and any(
        line.split()[:3] == ["/dev/block/by-name/userdata", "/data", "f2fs"]
        for line in fstab.splitlines()
    ), "Recovery no declara el formato esperado para userdata.")
    confirm("FORMATEAR ANDROID")
    device.unmount_data()
    (work / "formato-iniciado").touch()
    print(device.shell("twrp format data", timeout=1200))
    target_nodes(device, work, layout)
    check_f2fs(device, nodes["android"], layout["android"]["bytes"])
    (work / "android-formateado").touch()
    print("Los dos superbloques F2FS caben en la mitad Android.")


def install_ios(device, work):
    layout, _, rows = prepared(work)
    nodes = target_nodes(device, work, layout)
    require((work / "android-formateado").is_file(), "Primero formatea y verifica la mitad Android.")
    check_f2fs(device, nodes["android"], layout["android"]["bytes"])
    device.check_unmounted(nodes["ios"])
    for path, _, size, digest in rows:
        require(measure(path, size)[0] == digest, f"El insumo cambió: {path.name}")
    confirm("RESTAURAR IOS 16")
    for path, offset, size, digest in rows:
        device.write(path, nodes["ios"], offset, size, digest)
    check_plan(device, work, "gpt-propuesto")
    (work / "ios-verificado").touch()
    print("iOS 16 leído de vuelta y verificado. El selector se instala en el siguiente paso.")


def install_selector(device, work):
    layout, inputs, rows = prepared(work)
    nodes = target_nodes(device, work, layout)
    require((work / "ios-verificado").is_file(), "Primero restaura y comprueba iOS.")
    for _, offset, size, digest in (rows[0], rows[1], rows[3]):
        require(device.range_sha(nodes["ios"], offset, size) == digest, "El contenido de iOS cambió.")
    final, digest = select_boot(work)
    node = device.node("boot_b")
    current = device.range_sha(node, 0, BOOT_BYTES)
    backup = work / "boot_b-original.img"
    if current == digest:
        print("El selector ya está instalado y verificado.")
        return
    require(current == inputs["stock_b_sha"], "El boot_b del teléfono difiere de tu ROM de entrada.")
    if not backup.exists():
        temp = backup.with_suffix(".part")
        with temp.open("wb") as out:
            subprocess.run([*device.adb, "exec-out", f"dd if={node} bs=4M count=16"],
                           stdout=out, check=True, timeout=120)
        require(measure(temp, BOOT_BYTES)[0] == current, "Error al guardar el respaldo de boot_b.")
        temp.replace(backup)
    require(measure(backup, BOOT_BYTES)[0] == current, "El respaldo de boot_b no coincide.")
    confirm("INSTALAR BOOT_B")
    try:
        device.write(final, node, 0, BOOT_BYTES, digest)
    except (Exception, KeyboardInterrupt):
        device.write(backup, node, 0, BOOT_BYTES, current)
        print("Se restauró y verificó el boot_b original.")
        raise
    print("boot_b verificado. Selecciona el slot B en el gestor de arranque y reinicia.")


def build_ios18(work):
    lane = ROOT / "ios18"
    image_dir = work / "ios18-imagenes"
    image_dir.mkdir(exist_ok=True)
    kernel = ask_path("Arrastra el XNU de iOS 18 compilado para duchamp (Mach-O).")
    md0 = ask_path("Arrastra md0.apfs del port de iOS 18.")
    md1 = ask_path("Arrastra el overlay Redwood de iOS 18 en APFS (md1).")
    android = ask_path("Arrastra la Image ARM64 descomprimida del Recovery compatible.")
    system_map = ask_path("Arrastra el XTBL del System de iOS 18 generado para tu teléfono.")
    data_map = ask_path("Arrastra el XTBL del Data de iOS 18 generado para tu teléfono.")
    for path in (kernel, md0, md1, android, system_map, data_map):
        require(path.is_file(), f"Archivo faltante: {path.name}")
    loader = image_dir / "loader-ios18.bin"
    output = image_dir / "boot-ios18-experimental.img"
    require(not output.exists(), "Ya hay una imagen iOS 18 en esta sesión.")
    subprocess.run(["sh", str(lane / "build-loader.sh"), str(loader)], check=True)
    env = {**os.environ, "HAKIOS_KERNEL": str(kernel), "HAKIOS_LOADER": str(loader)}
    subprocess.run([sys.executable, str(lane / "tools/package-full18-boot.py"),
                    str(output), str(md0), str(md1), str(android), str(system_map), str(data_map)],
                   env=env, check=True)
    _, content, _ = boot_content(output)
    decoded = subprocess.check_output([os.environ.get("LZ4", "lz4"), "-dc"], input=content)
    md1_offset = 0x1400000 + ((md0.stat().st_size + 0x3fff) & ~0x3fff)
    data_magic, data_size, data_offset = struct.unpack_from("<4sIQ", decoded, 0xffff0)
    require(data_magic == b"VTBL" and data_size == data_map.stat().st_size, "Tabla de Data inválida.")
    for path, offset in ((kernel, 0x100000), (md0, 0x1400000), (md1, md1_offset),
                         (system_map, 0x60000), (data_map, data_offset)):
        require(decoded[offset:offset + path.stat().st_size] == path.read_bytes(),
                f"El candidato no contiene {path.name}.")
    print(f"Imagen iOS 18 experimental: {output}")
    print("Esta etapa solo empaqueta. Revisa la guía de iOS 18 para su esquema de pruebas.")


def audit_android(_work):
    package = ask_path("Arrastra el ZIP de la ROM Android.")
    slot = input("Slot activo antes de aplicar la OTA (a/b)\n> ").strip().lower()
    require(slot in ("a", "b"), "Usa el slot a o b.")
    subprocess.run([sys.executable, str(SELECTOR / "audit-rom.py"), str(package),
                    "--device", "duchamp", "--current-slot", slot], check=True)


def main():
    print("iPocOS · POCO X6 Pro · Android + iOS 16.7.16 · instalación limpia")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, help="Carpeta local de esta instalación.")
    config = parser.parse_args()
    work = (config.work or ask_path("Arrastra o escribe la ruta de una carpeta de trabajo fuera del teléfono.")).resolve()
    work.mkdir(parents=True, exist_ok=True)
    device = None
    actions = {
        "1": ("Leer GPT desde Recovery y preparar el reparto 50/50", snapshot_and_plan),
        "2": ("Preparar imágenes de iOS 16 y construir el selector localmente", build_images),
        "3": ("Aplicar y verificar GPT, luego reiniciar Recovery", change_gpt),
        "4": ("Formatear y verificar solo la mitad Android", format_android),
        "5": ("Restaurar y verificar iOS 16", install_ios),
        "6": ("Respaldar boot_b e instalar el selector", install_selector),
        "7": ("Deshacer solo el GPT antes de formatear", lambda d, w: change_gpt(d, w, restore=True)),
        "8": ("Auditar un ZIP de Android sin instalarlo", audit_android),
        "9": ("Empaquetar localmente una imagen experimental de iOS 18", build_ios18),
    }
    while True:
        print()
        for index, (name, _) in actions.items():
            print(f"{index}. {name}")
        choice = input("0. Salir\n> ").strip()
        if choice == "0":
            return
        if choice not in actions:
            continue
        try:
            if choice in {"2", "8", "9"}:
                actions[choice][1](work)
                continue
            if device is None:
                subprocess.run([os.environ.get("ADB", "adb"), "devices", "-l"], check=True)
                serial = input("Serie ADB del POCO en Recovery\n> ").strip()
                require(re.fullmatch(r"[A-Za-z0-9_.:-]+", serial), "Serie ADB inválida.")
                device = Recovery(serial)
            actions[choice][1](device, work)
        except (OSError, ValueError, KeyError, AssertionError, RuntimeError, subprocess.SubprocessError) as error:
            print(f"Paso detenido. {error}", file=sys.stderr)


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, EOFError):
        sys.exit(1)
