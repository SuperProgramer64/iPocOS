![iPocOS banner showing the front and back of a black POCO X6 Pro, with the Apple boot logo on its screen](assets/ipocos-banner.png)

# iPocOS

Archivo técnico del port experimental de **iOS 16.7.16** e **iOS 18.6.2** al **POCO X6 Pro** (`duchamp`, MediaTek Dimensity 8300-Ultra).

| Rama | Compilación | Estado del último ensayo |
| --- | --- | --- |
| [iOS 16.7.16](ios16/README.md) | `20H392` | Arrancó en hardware. La compilación experimental de huella llegó a la pantalla de código tras descargar el servicio Mesa, y después volvió a congelarse. |
| [iOS 18.6.2](ios18/README.md) | `22G100` | La compilación experimental v27 llegó a SpringBoard en hardware. Wi-Fi llegó a asociarse, el audio por altavoz se entrecortaba y Bluetooth seguía pendiente. |

## Código y documentación

- [Asistente de dualboot y particionado](selector/DUALBOOT.md). Ejecuta `python3 ipocos.py` y arrastra tus imágenes cuando se pidan.
- [Selector iPocOS](selector/BUILD.md) para iOS 16, Android y OrangeFox. Incluye código del cargador, temas, entrada táctil y herramientas de empaquetado.
- [Parches de hardware XNU](sources.json) con las revisiones base y los SHA-256 de ambas ramas. Son parches parciales para revisión. La compilación completa requiere piezas del entorno original.
- [Huella en iOS 16](ios16/fingerprint/README.md) con parches experimentales de iluminación y del sensor, el estado de la integración y el bloqueo pendiente.
- [Notas de ingeniería](docs/) sobre gráficos, rendimiento, Wi-Fi, audio y hápticos.

El repositorio se publica como archivo de fuentes y avances técnicos. Los insumos locales incluyen firmware, binarios de Apple, volcados y mapas propios de cada instalación. La integración de autenticación experimental se conserva en el repositorio mediante los parches del sensor y su documentación técnica. Cada rama usa sus propias imágenes de entrada, su propio XNU y sus propios mapas de almacenamiento. El IPSW de iOS 18 se identifica en [firmware.json](ios18/firmware.json). El ensayo físico queda pendiente desde el último estado documentado.

## Créditos

Los parches XNU indican su base de [Apple Open Source](https://github.com/apple-oss-distributions/xnu) y conservan el texto de licencia de cada árbol. Inter se distribuye con su [licencia OFL](selector/fonts/Inter-OFL.txt). Los demás archivos conservan sus avisos de origen. El banner es una composición editorial generada para este proyecto. [Referencias visuales](assets/REFERENCES.md)
