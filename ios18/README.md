# iOS 18.6.2 · 22G100

El port de iOS 18 usa XNU `11215.81.4` y su propio cargador, perfil de arranque y configuración de espacio de usuario. La revisión base y el SHA-256 del parche de hardware están en [sources.json](../sources.json). La [bitácora hasta v27](progress.md) detalla los ensayos de pantalla, audio, Wi-Fi, Bluetooth y almacenamiento.

- [Cargador](loader/) y [compilación del cargador](build-loader.sh).
- [Recetas de extracción y empaquetado](reference-recipes/) y [herramientas de diagnóstico](tools/).
- [Overlay de referencia](overlay-config/) y [manifiesto del IPSW](firmware.json).

Los scripts de referencia se ejecutaban con Clang, LLD o Zig, Xcode y dependencias de compilación HakiOS. Las rutas de entrada se adaptan a la instalación local. Los cambios de hardware pueden revisarse con `git apply --check` sobre la base XNU especificada. Ese parche parcial y las recetas documentan el port, cuya compilación integral en otro equipo sigue pendiente.

## Empaquetar desde el menú

Usa la opción **9** de `python3 ipocos.py` desde el repositorio. Aporta el kernel XNU de `duchamp`, un `md0.apfs` del perfil, el overlay Redwood como `md1.apfs`, la Image ARM64 de Recovery y los XTBL actuales de System y Data. Los [scripts de referencia](reference-recipes/) muestran cómo el ensayo puso el System y el HFS+ de iOS 18 en archivos separados, fijó las extensiones y comprobó sus hashes y posiciones. Usa el perfil de arranque y el almacenamiento de la misma prueba al generar esas tablas.

La opción **9** genera una imagen Android boot v4 en la carpeta de trabajo y comprueba los componentes tras descomprimirla. El arranque físico de esa imagen requiere la cadena de confianza de tu ROM y un plan de recuperación. Esta etapa no escribe al teléfono.
