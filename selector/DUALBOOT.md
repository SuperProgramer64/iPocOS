# Instalar iPocOS desde el menú

El flujo asistido prepara una instalación limpia de **Android e iOS 16.7.16** en un **POCO X6 Pro de 512 GB** con el esquema de referencia `duchamp`. Divide el espacio que hoy ocupa `userdata` en dos mitades. Android conserva su ROM instalada y usa un `userdata` F2FS nuevo. iOS usa una partición `hakios16` independiente. El selector se instala en `boot_b`.

**El paso de formato borra las apps, los ajustes y los archivos internos de Android.** Haz una copia externa que puedas restaurar. Conserva un medio para entrar a OrangeFox independientemente de `boot_b`. La sesión escribe y comprueba los dos GPT, pero una interrupción física durante el cambio de tabla puede requerir restauración manual desde los respaldos.

## Prepara los archivos

Necesitas Python 3.10+, Pillow, ADB, Clang para AArch64, LLD o Zig, LZ4 y, para ROM con AVB, `avbtool`. Se puede indicar una ruta de Zig con `ZIG`, una ruta de LLD con `LD_LLD` y una ruta de `avbtool` con `AVBTOOL`. Usa una terminal de macOS o Linux y una carpeta de trabajo local. El almacenamiento de respaldo debe admitir archivos de más de 4 GB.

| Archivo | Qué pide el menú |
| --- | --- |
| Paquete de arranque de iOS 16 | `boot16-selector-v1.bin` del perfil de referencia, 91 205 632 bytes. Su hash figura en [el preparador](prepare-ios16-volume.py). |
| System APFS | Imagen completa del mismo perfil, 6 067 331 072 bytes. La herramienta comprueba su primer bloque contra la tabla del paquete. |
| Data HFS+ | Imagen de 128 GiB del perfil, en bruto o comprimida con gzip. La herramienta lee el contenido completo y calcula su SHA-256. |
| `boot_a` stock | Volcado compatible de 64 MiB. El [constructor](build-splash.py) comprueba el perfil de referencia. |
| `boot_b` original | Volcado de 64 MiB de la ROM que actualmente ocupa B. Debe coincidir con el hash de una fuente de confianza y con el teléfono. |
| Sprite | PNG RGBA de 448 × 236 de tu elección para la animación del selector. |
| `boot_b` final y clave pública AVB | Cuando la ROM usa AVB, firma el candidato con la cadena de tu propia ROM y aporta la clave pública legítima para que `avbtool` verifique la firma. El menú compara también el kernel y el encabezado con su candidato. |

El IPSW original es un insumo para preparar el port. El menú necesita los tres artefactos de iOS de la tabla. La preparación desde un IPSW en blanco requiere el árbol de compilación del port y sus dependencias.

## Ejecuta el menú

```sh
python3 -m pip install -r selector/requirements.txt
python3 ipocos.py
```

Pega o arrastra los archivos cuando el menú pida sus rutas. Conserva la misma carpeta de trabajo durante toda la instalación.

1. Entra en OrangeFox. Comprueba que `adb devices -l` muestra el POCO como `recovery`. Usa **1** para guardar el GPT original y generar la propuesta 50/50. Comprueba las capacidades y conserva una copia del directorio `gpt-original` en otro disco.
2. Usa **2** para preparar el paquete y construir el candidato del slot B. Este trabajo se hace en el ordenador. Conserva los archivos de entrada en sus rutas. Si la ROM usa AVB, prepara el candidato firmado antes de continuar.
3. Usa **3** para aplicar el GPT. El menú comprueba el GPT original, el `boot_b` actual y el candidato. Escribe primero la copia de respaldo del GPT, luego la primaria, y verifica ambas. El teléfono vuelve a Recovery para releer las particiones.
4. Usa **4** para formatear la mitad de Android. El menú comprueba los nodos y el `fstab` antes de llamar a OrangeFox y lee ambos superbloques F2FS al terminar.
5. Usa **5** para restaurar y leer de vuelta el paquete, System, Data y su marcador. ADB permanece conectado durante toda la transferencia. El tiempo depende del enlace y del tamaño de Data.
6. Usa **6** para guardar el `boot_b` original, instalar el selector y leerlo de vuelta. El menú conserva el ramdisk y las demás particiones de arranque de la ROM. Arranca desde B, selecciona iOS 16 y comprueba el desbloqueo con tu código. Luego prueba Android y Recovery desde el mismo selector.

Si Recovery está en el slot A, cambia a B después de que el menú confirme el SHA-256 de `boot_b`. Puedes elegir el slot en Recovery o usar Fastboot. Sustituye `TU_SERIE` por el valor que aparece en `fastboot devices -l`.

```sh
adb -s TU_SERIE reboot bootloader
fastboot devices -l
fastboot -s TU_SERIE getvar product
fastboot -s TU_SERIE set_active b
fastboot -s TU_SERIE getvar current-slot
fastboot -s TU_SERIE reboot
```

Continúa si `product` devuelve `duchamp` y `current-slot` devuelve `b`. Si B no arranca, vuelve a Fastboot y selecciona A si comprobaste su arranque antes de empezar. El directorio de trabajo contiene `boot_b-original.img` para recuperar la imagen B de esa ROM.

Si el paso 3 se completó y el paso 4 aún no empezó, **7** restaura las dos tablas GPT originales. Después del formato, la recuperación de Android requiere su respaldo. **8** audita un ZIP de Android antes de una actualización que podría sustituir el arranque, las tablas o los volúmenes.

## iOS 18.6.2

**9** construye un candidato de arranque experimental a partir del XNU, los dos APFS de arranque, la imagen de Recovery y las tablas XTBL locales. El ensayo de iOS 18 guardó System y Data aislados en el almacenamiento de Android. Sus mapas dependen de sus archivos fijados y de esa instalación. Consulta [la guía de iOS 18](../ios18/README.md) antes de usar esta opción.

El menú de instalación 50/50 usa el perfil de iOS 16. Empaquetar iOS 18 es una operación local independiente. La convivencia de iOS 18 con el selector 50/50 no se ha validado.

## Verificación

En el ordenador se puede ejecutar `python3 -m unittest discover -s tests`. La reproducción del GPT y del paquete de iOS 16 se comparó con las salidas del ensayo anterior. El nuevo asistente aún necesita una instalación completa en otro teléfono para verificar la secuencia de escrituras y el arranque.
