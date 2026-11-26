"""The UFS driver's logic with no hardware: what it may send, what it finds, when it refuses to start."""
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'duchamp-kernel'
BLOCK = 4096


def run(program, *args):
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp) / 't.c'
        c.write_text('#include <stdint.h>\n#include <stdio.h>\n#include <string.h>\n#include <stdlib.h>\n#include "mtkufs_core.h"\n' + program)
        binary = Path(tmp) / 't'
        subprocess.run(['clang', '-std=c11', '-fsanitize=address,undefined', '-I', str(CORE), str(c), '-o', str(binary)],
                       check=True, capture_output=True)
        return subprocess.run([str(binary), *args], check=True, capture_output=True).stdout.decode()


class Whitelist(unittest.TestCase):
    """mtkufs_permitted(op, direction, write_flag, lun, lun_mask): 1 only for a read of an allowed unit."""

    def permitted(self, op, direction, write_flag, lun, mask=1 << 2):
        return int(run(f'int main(void) {{ printf("%d", mtkufs_permitted({op}, {direction}, {write_flag}, {lun}, {mask})); return 0; }}'))

    def test_reads_of_the_allowed_unit_pass(self):
        for op in (0x28, 0x88):    # READ(10), READ(16)
            self.assertEqual(self.permitted(op, 'MTKUFS_DIR_IN', 0, 2), 1, hex(op))

    def test_questions_that_change_nothing_pass(self):
        self.assertEqual(self.permitted(0x00, 'MTKUFS_DIR_NONE', 0, 2), 1)   # TEST UNIT READY
        self.assertEqual(self.permitted(0x12, 'MTKUFS_DIR_IN', 0, 2), 1)     # INQUIRY
        self.assertEqual(self.permitted(0x25, 'MTKUFS_DIR_IN', 0, 2), 1)     # READ CAPACITY(10)

    def test_every_write_is_refused(self):
        for op in (0x2a, 0x8a, 0x0a, 0x2e, 0x42, 0x35, 0x91, 0x93):   # WRITE, UNMAP, SYNCHRONIZE, WRITE SAME ...
            self.assertEqual(self.permitted(op, 'MTKUFS_DIR_OUT', 1, 2), 0, hex(op))

    def test_a_write_dressed_as_a_read_is_refused(self):
        self.assertEqual(self.permitted(0x2a, 'MTKUFS_DIR_IN', 0, 2), 0)
        self.assertEqual(self.permitted(0x2a, 'MTKUFS_DIR_NONE', 0, 2), 0)

    def test_a_read_with_write_flag_or_outbound_data_is_refused(self):
        self.assertEqual(self.permitted(0x28, 'MTKUFS_DIR_IN', 1, 2), 0)
        self.assertEqual(self.permitted(0x28, 'MTKUFS_DIR_OUT', 0, 2), 0)

    def test_other_units_are_refused(self):
        self.assertEqual(self.permitted(0x28, 'MTKUFS_DIR_IN', 0, 0), 0)     # the preloader's
        self.assertEqual(self.permitted(0x28, 'MTKUFS_DIR_IN', 0, 0xc4), 0)  # well known: RPMB
        self.assertEqual(self.permitted(0x28, 'MTKUFS_DIR_IN', 0, 8), 0)


class HostState(unittest.TestCase):
    """mtkufs_host_check(cap, hcs, hce, mem_cfg, dbr, rsr): 0 usable, otherwise why not."""

    GOOD = dict(cap=0x1587071f, hcs=0xf, hce=1, mem_cfg=0, dbr=0, rsr=1)

    def check(self, **change):
        v = {**self.GOOD, **change}
        return int(run('int main(void) {{ printf("%d", mtkufs_host_check({cap}, {hcs}, {hce}, {mem_cfg}, {dbr}, {rsr})); return 0; }}'.format(**v)))

    def test_a_host_left_running_in_legacy_mode_is_usable(self):
        self.assertEqual(self.check(), 0)

    def test_a_host_that_is_off_is_refused(self):
        self.assertNotEqual(self.check(hce=0), 0)

    def test_no_device_present_is_refused(self):
        self.assertNotEqual(self.check(hcs=0xe), 0)

    def test_list_not_ready_is_refused(self):
        self.assertNotEqual(self.check(hcs=0xd), 0)

    def test_multi_circular_queue_mode_is_refused(self):
        # UFS 4.0: in MCQ the legacy doorbell does nothing, and this driver has no queues yet
        self.assertNotEqual(self.check(mem_cfg=1), 0)

    def test_commands_in_flight_are_refused(self):
        self.assertNotEqual(self.check(dbr=1), 0)

    def test_all_ones_means_the_block_is_not_answering(self):
        self.assertNotEqual(self.check(cap=0xffffffff), 0)
        self.assertNotEqual(self.check(cap=0), 0)


def gpt(entries, entry_size=128, count=128, corrupt=None):
    """A GPT as it lies on a 4 KiB-block unit: LBA 0 protective, LBA 1 header, LBA 2.. entries."""
    table = bytearray(entry_size * count)
    for i, (name, first, last) in enumerate(entries):
        e = bytearray(entry_size)
        e[0:16] = b'\x11' * 16
        e[16:32] = b'\x22' * 16
        struct.pack_into('<QQ', e, 32, first, last)
        encoded = name.encode('utf-16-le')
        e[56:56 + len(encoded)] = encoded
        table[i * entry_size:(i + 1) * entry_size] = e
    header = bytearray(92)
    header[0:8] = b'EFI PART'
    struct.pack_into('<IIII', header, 8, 0x00010000, 92, 0, 0)
    struct.pack_into('<QQQQ', header, 24, 1, 1000, 6, 900)
    struct.pack_into('<QIII', header, 72, 2, count, entry_size, zlib.crc32(bytes(table)))
    struct.pack_into('<I', header, 16, zlib.crc32(bytes(header)))
    if corrupt == 'header':
        header[40] ^= 1
    if corrupt == 'table':
        table[0] ^= 1
    return bytes(header) + bytes(BLOCK - 92) + bytes(table)


class GptSearch(unittest.TestCase):
    PROGRAM = r'''
int main(int argc, char **argv) {
    static uint8_t buf[1 << 20];
    FILE *f = fopen(argv[1], "rb");
    size_t n = fread(buf, 1, sizeof(buf), f);
    uint64_t first = 0, last = 0;
    int r = mtkufs_gpt_find(buf, n, %d, argv[2], &first, &last);
    printf("%%d %%llu %%llu", r, (unsigned long long)first, (unsigned long long)last);
    return 0;
}
'''

    def find(self, blob, name, block=BLOCK):
        with tempfile.NamedTemporaryFile() as f:
            f.write(blob)
            f.flush()
            r, first, last = run(self.PROGRAM % block, f.name, name).split()
        return int(r), int(first), int(last)

    TABLE = [('nvram', 100, 199), ('boot_b', 200, 16583), ('userdata', 20000, 90000)]

    def test_finds_a_partition_by_name(self):
        self.assertEqual(self.find(gpt(self.TABLE), 'userdata'), (0, 20000, 90000))
        self.assertEqual(self.find(gpt(self.TABLE), 'boot_b'), (0, 200, 16583))

    def test_a_name_must_match_whole(self):
        self.assertNotEqual(self.find(gpt(self.TABLE), 'boot')[0], 0)
        self.assertNotEqual(self.find(gpt(self.TABLE), 'user')[0], 0)

    def test_a_missing_partition_is_an_error(self):
        self.assertNotEqual(self.find(gpt(self.TABLE), 'darwin')[0], 0)

    def test_no_signature_is_not_a_table(self):
        self.assertNotEqual(self.find(bytes(BLOCK * 4), 'userdata')[0], 0)

    def test_a_damaged_header_is_not_believed(self):
        self.assertNotEqual(self.find(gpt(self.TABLE, corrupt='header'), 'userdata')[0], 0)

    def test_a_damaged_table_is_not_believed(self):
        self.assertNotEqual(self.find(gpt(self.TABLE, corrupt='table'), 'userdata')[0], 0)

    def test_a_table_longer_than_the_buffer_is_refused(self):
        self.assertNotEqual(self.find(gpt(self.TABLE)[:BLOCK + 512], 'userdata')[0], 0)


class Commands(unittest.TestCase):
    def test_read10_is_big_endian_and_passes_the_whitelist(self):
        out = run(r'''
int main(void) {
    uint8_t cdb[16];
    mtkufs_cdb_read10(cdb, 0x01020304u, 0x0506);
    for (int i = 0; i < 10; i++) printf("%02x", cdb[i]);
    printf(" %d", mtkufs_permitted(cdb[0], MTKUFS_DIR_IN, 0, 2, 1 << 2));
    return 0;
}
''')
        self.assertEqual(out, '28000102030400050600 1')


class Utp(unittest.TestCase):
    """The structures the host and the device read, byte for byte. UFSHCI 3.0, 6.1 and JESD220's UPIU."""

    def bytes_of(self, body, length):
        out = run('int main(void) { static uint8_t b[8192]; int r = 0; (void)r; ' + body +
                  f' printf("%d ", r); for (int i = 0; i < {length}; i++) printf("%02x", b[i]); return 0; }}')
        r, data = out.split()
        return int(r), bytes.fromhex(data)

    def test_request_descriptor_for_a_read(self):
        _, b = self.bytes_of('mtkufs_utrd_fill(b, 0x11223344c080ULL, MTKUFS_DIR_IN, 3);', 32)
        dw = struct.unpack('<8I', b)
        self.assertEqual(dw[0], 1 << 28 | 0x04000000)         # UFS storage, device to host, no interrupt
        self.assertEqual(dw[2], 0xf)                          # OCS: invalid until the host answers
        self.assertEqual((dw[4], dw[5]), (0x3344c080, 0x1122))
        self.assertEqual(dw[6], 128 | 128 << 16)              # response: 512 bytes at 512, in dwords
        self.assertEqual(dw[7], 3 | 256 << 16)                # three entries at 1024, in dwords

    def test_request_descriptor_without_data_has_no_direction(self):
        _, b = self.bytes_of('mtkufs_utrd_fill(b, 0x1000ULL, MTKUFS_DIR_NONE, 0);', 32)
        self.assertEqual(struct.unpack('<I', b[:4])[0], 1 << 28)

    def test_nop_out(self):
        _, b = self.bytes_of('mtkufs_upiu_nop(b, 7);', 32)
        self.assertEqual(b[0], 0x00)
        self.assertEqual(b[3], 7)
        self.assertEqual(b[4:], bytes(28))

    def test_only_fdeviceinit_can_be_set(self):
        _, b = self.bytes_of('mtkufs_upiu_set_device_init(b, 9);', 32)
        self.assertEqual((b[0], b[3], b[5], b[12], b[13]), (0x16, 9, 0x81, 6, 1))

    def test_reading_fdeviceinit(self):
        _, b = self.bytes_of('mtkufs_upiu_read_device_init(b, 9);', 32)
        self.assertEqual((b[0], b[3], b[5], b[12], b[13]), (0x16, 9, 0x01, 5, 1))

    def test_the_flag_answer_is_the_low_byte_of_the_value(self):
        r = run('int main(void) { uint8_t b[32] = {0}; b[6] = 0; b[23] = 1; printf("%d", mtkufs_query_flag(b)); return 0; }')
        self.assertEqual(int(r), 1)
        r = run('int main(void) { uint8_t b[32] = {0}; b[6] = 0xfc; b[23] = 1; printf("%d", mtkufs_query_flag(b)); return 0; }')
        self.assertEqual(int(r), -1)

    def test_a_read_command(self):
        r, b = self.bytes_of('uint8_t c[16]; mtkufs_cdb_read10(c, 0x01020304, 256);'
                             'r = mtkufs_upiu_command(b, 2, 5, c, MTKUFS_DIR_IN, 1 << 20, 1u << 2);', 32)
        self.assertEqual(r, 0)
        self.assertEqual((b[0], b[1], b[2], b[3]), (0x01, 0x40, 2, 5))
        self.assertEqual(b[12:16], (1 << 20).to_bytes(4, 'big'))
        self.assertEqual(b[16:26], bytes([0x28, 0, 1, 2, 3, 4, 0, 1, 0, 0]))

    def test_no_write_can_be_built(self):
        for op, direction in ((0x2a, 'MTKUFS_DIR_OUT'), (0x2a, 'MTKUFS_DIR_IN'), (0x8a, 'MTKUFS_DIR_OUT'), (0x42, 'MTKUFS_DIR_OUT'), (0x35, 'MTKUFS_DIR_NONE')):
            r, b = self.bytes_of(f'uint8_t c[16] = {{{op}}}; r = mtkufs_upiu_command(b, 2, 5, c, {direction}, 4096, 1u << 2);', 32)
            self.assertEqual(r, -1, hex(op))
            self.assertEqual(b, bytes(32), 'a refused command leaves nothing to send')

    def test_no_other_unit_can_be_read(self):
        for lun in (0, 1, 3, 0xc4):
            r, _ = self.bytes_of(f'uint8_t c[16]; mtkufs_cdb_read10(c, 0, 1); r = mtkufs_upiu_command(b, {lun}, 5, c, MTKUFS_DIR_IN, 4096, 1u << 2);', 32)
            self.assertEqual(r, -1, lun)

    def test_scatter_list_is_split_at_256k(self):
        r, b = self.bytes_of('r = mtkufs_prdt_fill(b, 4, 0x1c0000000ULL, 0x90000);', 64)
        self.assertEqual(r, 3)
        rows = [struct.unpack('<4I', b[i:i + 16]) for i in (0, 16, 32)]
        self.assertEqual(rows[0], (0xc0000000, 1, 0, 0x3ffff))
        self.assertEqual(rows[1], (0xc0040000, 1, 0, 0x3ffff))
        self.assertEqual(rows[2], (0xc0080000, 1, 0, 0xffff))

    def test_scatter_list_refuses_what_does_not_fit(self):
        r, _ = self.bytes_of('r = mtkufs_prdt_fill(b, 2, 0x1000ULL, 0x80001);', 16)
        self.assertEqual(r, -1)

    def test_a_good_scsi_answer(self):
        self.assertEqual(run('int main(void) { uint8_t b[32] = {0x21}; printf("%d", mtkufs_response_status(b)); return 0; }'), '0')

    def test_what_the_phones_unit_answered_is_a_check_condition(self):
        # measured: 21 00 02 05 00 00 01 02, a target failure carrying CHECK CONDITION and sense data
        self.assertEqual(run('int main(void) { uint8_t b[32] = {0x21, 0, 2, 5, 0, 0, 1, 2}; printf("%d", mtkufs_response_status(b)); return 0; }'), '2')

    def test_a_failed_scsi_answer(self):
        self.assertEqual(run('int main(void) { uint8_t b[32] = {0x21}; b[7] = 2; printf("%d", mtkufs_response_status(b)); return 0; }'), '2')
        self.assertEqual(run('int main(void) { uint8_t b[32] = {0x21}; b[6] = 1; printf("%d", mtkufs_response_status(b)); return 0; }'), '-1')
        self.assertEqual(run('int main(void) { uint8_t b[32] = {0x20}; printf("%d", mtkufs_response_status(b)); return 0; }'), '-1')


class Gear(unittest.TestCase):
    def picked(self, device_max, wanted):
        return int(run(f'int main(void) {{ printf("%u", mtkufs_pick_gear({device_max}, {wanted})); return 0; }}'))

    def test_never_above_what_the_link_says(self):
        self.assertEqual(self.picked(4, 5), 4)
        self.assertEqual(self.picked(5, 3), 3)

    def test_a_link_that_says_nothing_stays_at_one(self):
        self.assertEqual(self.picked(0, 5), 1)

    def test_adaptation_only_from_gear_four(self):
        self.assertEqual(run('int main(void) { printf("%u %u %u", mtkufs_adapt(3), mtkufs_adapt(4), mtkufs_adapt(5)); return 0; }'), '3 1 1')


class ExtentTable(unittest.TestCase):
    """A file's blocks on the unit: 'XTBL', count, size, then logical, physical, length, crc of the first 4 KiB."""

    def table(self, rows, size=None, magic=0x4c425458):
        size = sum(r[2] for r in rows) if size is None else size
        data = struct.pack('<IIQ', magic, len(rows), size)
        for logical, physical, length, crc in rows:
            data += struct.pack('<QQQQ', logical, physical, length, crc)
        return data

    def check(self, data, room=None):
        room = len(data) if room is None else room
        literal = ','.join(str(x) for x in data) or '0'
        return int(run(f'static const uint8_t t[] = {{{literal}}}; int main(void) {{ printf("%d", mtkufs_table_check(t, {room})); return 0; }}'))

    def test_a_good_table_counts_its_rows(self):
        self.assertEqual(self.check(self.table([(0, 0x1000, 0x2000, 1), (0x2000, 0x9000, 0x1000, 2)])), 2)

    def test_wrong_magic(self):
        self.assertEqual(self.check(self.table([(0, 0x1000, 0x1000, 1)], magic=1)), -1)

    def test_a_hole_in_the_file(self):
        self.assertEqual(self.check(self.table([(0, 0x1000, 0x1000, 1), (0x2000, 0x9000, 0x1000, 2)], size=0x3000)), -1)

    def test_rows_that_do_not_add_up_to_the_size(self):
        self.assertEqual(self.check(self.table([(0, 0x1000, 0x1000, 1)], size=0x2000)), -1)

    def test_a_row_not_on_a_block(self):
        self.assertEqual(self.check(self.table([(0, 0x1001, 0x1000, 1)])), -1)
        self.assertEqual(self.check(self.table([(0, 0x1000, 0x1001, 1)])), -1)

    def test_more_rows_than_room(self):
        data = self.table([(0, 0x1000, 0x1000, 1)])
        self.assertEqual(self.check(data, room=len(data) - 1), -1)

    def test_chunks_cover_the_row_in_order(self):
        out = run("""int main(void) {
            uint64_t done = 0; uint32_t lba, blocks;
            while (mtkufs_next_chunk(0x10000ULL, 0x5000, 0x200000ULL, 0x2000, &done, &lba, &blocks))
                printf("%u+%u ", lba, blocks);
            return 0; }""")
        # the partition starts at block 0x200000; the extent at byte 0x10000 of it
        self.assertEqual(out.split(), [f'{0x200010}+2', f'{0x200012}+2', f'{0x200014}+1'])


class Writable(unittest.TestCase):
    """A write can only ever reach the blocks of the one file whose table the loader handed over."""

    TABLE = 'static uint8_t t[16 + 2 * 32];' \
            'static void make(void) {' \
            '  mtkufs_put32(t, MTKUFS_TABLE_MAGIC); mtkufs_put32(t + 4, 2); mtkufs_put32(t + 8, 0x5000);' \
            '  mtkufs_put32(t + 16, 0); mtkufs_put32(t + 24, 0x10000); mtkufs_put32(t + 32, 0x2000);' \
            '  mtkufs_put32(t + 48, 0x2000); mtkufs_put32(t + 56, 0x90000); mtkufs_put32(t + 64, 0x3000); }\n'

    def mapped(self, at, length):
        return run(self.TABLE + 'int main(void) { make(); uint32_t lba = 0, blocks = 0;'
                   f' int r = mtkufs_map(t, 2, 0x200000, {at}, {length}, &lba, &blocks); printf("%d %x %u", r, lba, blocks); return 0; }}')

    def test_the_start_of_the_file(self):
        self.assertEqual(self.mapped(0, 0x1000), f'0 {0x200010:x} 1')

    def test_a_request_is_cut_at_the_end_of_its_extent(self):
        self.assertEqual(self.mapped(0x1000, 0x2000), f'0 {0x200011:x} 1')

    def test_the_second_extent(self):
        self.assertEqual(self.mapped(0x3000, 0x1000), f'0 {0x200091:x} 1')

    def test_a_table_of_thousands_of_extents_is_searched_not_walked(self):
        source = (CORE / 'mtkufs_core.h').read_text().split('static inline int mtkufs_map', 1)[1].split('\n}\n', 1)[0]
        self.assertIn('middle', source)
        out = run('static uint8_t t[16 + 32 * 40000]; int main(void) { mtkufs_put32(t, MTKUFS_TABLE_MAGIC); mtkufs_put32(t + 4, 40000);'
                  ' uint64_t size = 40000ull * 4096; mtkufs_put32(t + 8, (uint32_t)size); mtkufs_put32(t + 12, (uint32_t)(size >> 32));'
                  ' for (uint32_t i = 0; i < 40000; i++) { uint8_t *r = t + 16 + 32 * i; uint64_t l = (uint64_t)i * 4096, p = l * 3;'
                  ' mtkufs_put32(r, (uint32_t)l); mtkufs_put32(r + 4, (uint32_t)(l >> 32)); mtkufs_put32(r + 8, (uint32_t)p); mtkufs_put32(r + 12, (uint32_t)(p >> 32)); mtkufs_put32(r + 16, 4096); }'
                  ' uint32_t lba = 0, blocks = 0; int a = mtkufs_map(t, 40000, 0, 39999ull * 4096, 4096, &lba, &blocks); printf("%d %u %u", a, lba, blocks); return 0; }')
        self.assertEqual(out, f'0 {39999 * 3} 1')

    def test_past_the_end_of_the_file_is_refused(self):
        self.assertEqual(self.mapped(0x5000, 0x1000).split()[0], '-1')

    def test_not_on_a_block_is_refused(self):
        self.assertEqual(self.mapped(0x800, 0x1000).split()[0], '-1')
        self.assertEqual(self.mapped(0, 0x800).split()[0], '-1')

    def test_a_write_command_is_big_endian_with_the_write_flag(self):
        out = run('int main(void) { uint8_t b[32] = {0}; int r = mtkufs_upiu_write(b, 2, 7, 0x01020304, 2, 1u << 2);'
                  ' printf("%d %02x %02x %02x %02x %02x %02x %02x %02x %02x", r, b[0], b[1], b[2], b[3], b[16], b[18], b[21], b[24], b[15]); return 0; }')
        self.assertEqual(out, '0 01 20 02 07 2a 01 04 02 00')

    def test_a_write_to_another_unit_cannot_be_built(self):
        for lun in (0, 1, 3, 0xc4):
            out = run(f'int main(void) {{ uint8_t b[32] = {{0}}; printf("%d %d", mtkufs_upiu_write(b, {lun}, 7, 1, 1, 1u << 2), b[0]); return 0; }}')
            self.assertEqual(out, '-1 0', lun)

    def test_flushing_the_units_cache(self):
        out = run('int main(void) { uint8_t b[32] = {0}; int r = mtkufs_upiu_sync(b, 2, 9, 1u << 2); printf("%d %02x %02x %02x", r, b[0], b[1], b[16]); return 0; }')
        self.assertEqual(out, '0 01 00 35')


class VarMarker(unittest.TestCase):
    """The data volume's last block says which table it belongs to: a file that was deleted or moved fails it, so nothing is written."""

    BODY = 'static uint8_t t[48], b[4096]; int main(void) { mtkufs_put32(t, MTKUFS_TABLE_MAGIC); mtkufs_put32(t + 4, 1); ' \
           'memcpy(b, MTKUFS_VAR_MARKER, 16); mtkufs_put32(b + 16, mtkufs_crc32(t, 48)); '

    def test_the_right_marker(self):
        self.assertEqual(run(self.BODY + 'printf("%d", mtkufs_var_marker_ok(b, t, 48)); return 0; }'), '1')

    def test_a_zero_block(self):
        self.assertEqual(run(self.BODY + 'memset(b, 0, 4096); printf("%d", mtkufs_var_marker_ok(b, t, 48)); return 0; }'), '0')

    def test_a_marker_of_another_table(self):
        self.assertEqual(run(self.BODY + 't[47] ^= 1; printf("%d", mtkufs_var_marker_ok(b, t, 48)); return 0; }'), '0')


class HfsMount(unittest.TestCase):
    """HFS Plus switches a device to 512-byte sectors to count it, and fails the mount with ENXIO if refused (hfs_mountfs)."""

    def test_the_driver_agrees_to_512_and_counts_by_the_size_set(self):
        source = Path('/path/to/hakios-build-tools/drivers/storage/hakios.mtkufs.c').read_text()
        ioctl = source.split('var_ioctl(', 1)[1].split('\n}\n', 1)[0]
        self.assertIn('v->sector = *(uint32_t *)data', ioctl)
        self.assertIn('v->bytes / v->sector', ioctl)
        self.assertNotIn('ENOTSUP', ioctl)

    def test_a_request_counts_blocks_in_the_size_set(self):
        source = Path('/path/to/hakios-build-tools/drivers/storage/hakios.mtkufs.c').read_text()
        self.assertIn('(uint64_t)buf_blkno(bp) * v->sector', source)


if __name__ == '__main__':
    unittest.main()


class Polling(unittest.TestCase):
    """(trial 99) A read polled 5 us at a time for 1 ms, then slept a millisecond or more a look (IOSleep): a read of a
    few ms paid the scheduler's lateness on top. Now 4 ms of 5 us looks before sleeping."""

    def test_the_slot_is_polled_four_milliseconds_before_sleeping(self):
        from pathlib import Path
        s = Path('/path/to/hakios-build-tools/drivers/storage/hakios.mtkufs.c').read_text()
        ring = s.split('ring(int direction, uint32_t rows)\n{', 1)[1].split('\n}\n', 1)[0]
        self.assertIn('if (i < 800) {', ring)
        self.assertIn('else if (i > 800 + 10000) {', ring)
