# iOS 16.7.16 · 20H392

Esta rama conserva el cargador de `duchamp`, una selección de código de espacio de usuario, herramientas de gráficos y el parche de hardware basado en XNU `8796.121.2`. La revisión exacta y el hash están en [sources.json](../sources.json). Los [scripts XNU](build/) conservan la receta original y requieren las herramientas de compilación HakiOS y sus dependencias externas.

El selector comprueba un mapa de extensiones y el CRC del paquete de arranque. El fallo inicial de `fod20` tuvo dos causas de empaquetado. El pie AVB de `boot_b` se había añadido sobre un prefijo demasiado corto, truncando el flujo LZ4. Por separado, el volumen APFS de arranque se había escrito dentro del volumen anterior. La reconstrucción restaura Redwood en `0x1404000` dentro del paquete local, calcula sus tamaños y valida el APFS y el selector antes de escribir. Los rangos de disco se derivan de cada instalación.

El arranque reparado respondió por USB como iOS 16.7.16. El [registro de la huella experimental](fingerprint/README.md) explica por qué la interfaz quedó bloqueada y qué falta validar con el teléfono.
