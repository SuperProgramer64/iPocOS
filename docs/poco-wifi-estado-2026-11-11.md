# Wi‑Fi POCO X6 Pro (MT6897): estado, 2026-11-11 04:40

## Qué funciona ya (probado en el teléfono, pruebas wifi4–wifi15)
- El firmware Wi‑Fi arranca (calibración de RF igual que en Android) y se enciende **al arrancar el sistema**, en segundo plano.
- **Escaneo**: la lista sale en Ajustes con 2,4 y 5 GHz, y **la potencia de cada red es real** (las barras de la lista cambian).
- **Conexión WPA2‑PSK**: autenticación, asociación con **WMM + HT 2×2 + VHT 2×2 a 80 MHz**, handshake de 4 pasos (`lx_wpa.c`) y claves instaladas.
- **Datos**: DHCP, DNS y HTTPS. Con la red elegida a mano en Ajustes, sale el **tick azul**.
- **Velocidad**: 2 Mbit/s en legacy → **~31 Mbit/s** con HT/VHT (50 MB en 13 s).
- MAC propia del teléfono (la del NVRAM, como Android).

## Fallos abiertos
1. **Icono de Wi‑Fi gris en la barra de estado.** SpringBoard pinta las barras con el evento LINK QUALITY de wifid. wifi15 manda `APPLE80211_M_LINK_QUALITY` (17) cada 2 s con `{rssi, tx_rate}`, pero el formato de ese evento está **sin confirmar**. Si sigue gris, hay que ver qué espera wifid (IO80211.framework en la caché dyld) y si pregunta otros IOCTL (LQM, `TXRATE`, `RATE`).
2. **El auto‑join de wifid no conecta al arrancar.** wifid escanea, ve la red (`rssi=-56…-62`) y la descarta: *"Join candidate … is not allowed (Below minimum RSSI threshold)"*, y luego *"auto-join failed with no network found"*. Sin auto‑join, al entrar en Ajustes sale "sin conexión" y sin icono, hasta tocar la red a mano.
   - Ya probado: dar ruido (−92 dBm) y SNR en los resultados de escaneo (wifi14). **No bastó.**
   - Hipótesis por mirar:
     - el umbral lo calcula CoreWiFi con otro campo del resultado (flags del canal `0x92`, `age`, tasas);
     - o compara con algo del registro de la red conocida.
   - Hay que encontrar la comprobación en CoreWiFi (el texto no aparece literal en la caché dyld; buscar la descripción del error 1 de los motivos de "not allowed").
3. **2–3 s al encender** solo si el firmware no estaba arrancado. Desde wifi14 arranca al inicio y los escaneos esperan a que esté listo; falta confirmar que ya no se nota.
4. **Velocidad**: todo (también los datos) sale por el anillo de comandos 15, sin agregación propia en TX. Para llegar al máximo:
   - datos por el anillo 0 con TXD + TXP (tokens);
   - QoS data en TX;
   - reordenación de A‑MPDU en RX;
   - anillos RX más grandes;
   - interrupciones en lugar de sondeo.

   En wifi15 el envío ya es asíncrono; hay que medirlo.
5. Bluetooth: sin empezar.

## Lo que hacía falta (por si hay que rehacerlo)
1. Primer `ACCESS_REG` a `0x88000000` (TOP_HVR), no a `0x70010200`; `PQ_ID` 0. El 6897 usa la descarga por LK, así que basta `FW_IMAGE_START` (0x42).
2. Antes del arranque, `PHY_ACTION` (init 0x08, evento 0x05): FEM sin pines y calibración FORCE con 280 B (tags 7–9 y 21) del NVRAM Wi‑Fi del teléfono. Tras el arranque: `BASIC_CONFIG`, filtro RX `0xf`, NVRAM en fragmentos de 1500 B (0x48) y dominio (0x0F).
3. **No poner GPIO119 en modo TCXO**: el teléfono es 52M co-clock, y con ese pin la radio no recibía nada.
4. Las tramas de gestión llegan como RX tipo 7 con subtipo `0x3801`, no como eventos.
5. Gestión y EAPOL con **tasa fija mínima** (6M OFDM en 5 GHz, 1M CCK en 2,4 GHz). Los datos salen como trama 802.11 (ToDS + LLC/SNAP) por el anillo 15 en formato CMD: el formato TXD de datos en ese anillo atasca el DMA.
6. MAC propia del NVRAM (offset 4): el router bloqueaba la MAC inventada tras un handshake fallido.
7. configd no tenía conjunto de red ni servicios en `/var`: `/redwood/bin/wifisvc make` (`duchamp-userland/usbmux/wifisvc.c`) los crea, y persisten.
8. Potencia real: RCPI del grupo 3 del RXD (palabra 1, la mejor de las dos antenas), RCPI/2 − 110.

## Archivos
- Driver: `~/Downloads/hakios-xnu-kernel/drivers/power/hakios.mtk_conn.c`. Para compilar, copiar a `xnu-src/…/bsd/dev/` junto con `wifi/lx/src/lx_wpa.{c,h}` y `drivers/wifi/hakios.apple80211.c`, y luego `./xnu-build.sh -j8 build`.
- Capa iOS: `drivers/wifi/hakios.apple80211.c` (ruido/SNR en escaneos, NOISE 17, RATE 8, evento LINK_QUALITY).
- Imagen buena: kernel `userland150/hakios-kernel.wifi15` + `root187.apfs` (lleva `fw/wifi_nvram.bin` y `/redwood/bin/wifisvc`). La anterior, comprobada: `hakios-kernel.wifi13`.
- El NVRAM Wi‑Fi del teléfono es privado: está en `private/poco-conn/nvram/WIFI`, nunca en el repositorio.
- Referencias (privadas): `private/poco-conn/ref-gpl/gen4m/` (driver GPL de soc7_0), `private/poco-conn/ko/wlan_drv_gen4m_6897.ko` y `private/poco-conn/android-dmesg-boot.txt` (la secuencia real de Android).

## Pruebas
- `/tmp/pack_wifiN.sh` (espera a que acabe la anterior, empaqueta y lanza `/tmp/run_wifiN.sh`) + `/tmp/drive_wifiN.sh` (captura los logs). Logs: `wifiN-live.log` (kernel en vivo) y `wifiN-syslog.log` (wifid, configd, SpringBoard).
- Herramientas por USB: `net_test show|dhcp|fetch URL|store PATRÓN`, `wifisvc`, `shot` (captura JPEG), `connctl N`, `endrun`.
