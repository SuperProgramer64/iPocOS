# POCO 60 fps: investigación externa cruzada con nuestras medidas — 12 nov 2026

Solo lectura y análisis: no se tocó el teléfono, `drivers/gpu` ni `xnu-src` (Codex trabaja ahí).
Las medidas propias salen de `poco-60fps-drains-2026-11-11.md` y `poco-fullscreen-copy-audit-2026-11-12.md`.

## Qué se buscó y qué apareció

- **Reddit**: no apareció ningún hilo útil sobre Mali G615/G715 con Mesa o PanVK.
- **GitHub**: salieron repositorios que ya usábamos (`mt6897-devs`, `panvk-kbase-android`, etc.).
  No hay una guía de ajuste a 60 fps para este SoC.
- **Lo que sí hay**: listas de correo del kernel (Panthor), blogs de Collabora, guías de Arm y
  charlas de XDC. Es información de arquitectura, no recetas. Todo lo que sigue es **hipótesis
  hasta medirlo en el teléfono**, y así está marcado.

Nuestra pila ya usa Mesa 26.3.0-rc3, así que el rediseño de framebuffers de PanVK (Mesa 26.1) ya
está dentro. Sus ganancias medidas son de MSAA (590→2605 fps en 2x; 96→2483 en 16x, en un
Chromebook MediaTek) y el propio autor no espera más de 2x en escenas reales. **No es una palanca
para el compositor.**

## Lo que dicen nuestras medidas (lo más fuerte)

1. **El gobernador de GPU no ve los cuadros perdidos.** En YouTube, la GPU alterna ~5 s a 1400 MHz
   y ~5 s a 820 MHz. A 1400: 48–54 cambios/s; a 820: 36–38. La ocupación se queda en ~45 % a 820
   (CPU y GPU van en serie), así que nunca sube. Es el hallazgo con mejor evidencia.
2. **La CPU salta sin parar entre 600 y 3200 MHz** (125–153 cambios cada 5 s) mientras el dominio
   A510 queda fijo en 480 MHz con 74 % de carga. `backboardd` gasta 130 % de un núcleo de media,
   la mitad en kernel.
3. **Esperas de CoreAnimation de hasta 187 ms** en `waitUntilScheduled` (media 1,2 ms). Un máximo
   así suele ser una compilación de pipeline la primera vez, no el ritmo normal. No está
   confirmado.
4. **Vaciados de la GPU en CPU** (`hp_retire(c,1)`, seis puntos). Hay candidato `claude-drain` y
   contadores, sin probar físicamente.
5. **Rotación de 90°**: 10,0 ms por cuadro frente a 0,9 ms sin rotar (benchmark incompleto: solo
   dos filas antes de cortarse el USB). Importa en apps en horizontal y vídeo a pantalla completa,
   no en Home en vertical.

## Lo que aportan las fuentes externas

| Fuente | Qué dice | Qué hacer con ello | Confianza |
|---|---|---|---|
| [Panthor: scheduler](https://lists.freedesktop.org/archives/dri-devel/2024-February/441471.html) | Por tiempo compartido; con **menos grupos que ranuras** el tick se apaga y el firmware planifica solo; con más, cada grupo corre por turnos. | Contar cuántos grupos CSF crea `backboardd` y cuántas ranuras da el firmware. Si hay más grupos que ranuras, el tick añade latencia. | Media |
| [XDC 2025, Panthor](https://indico.freedesktop.org/event/10/contributions/407/attachments/242/325/XDC%202025%20final.pdf) | 2025: **prioridad de tiempo real para grupos**. En diapositivas: gobernador/DVFS propio, contadores de rendimiento y trazas ftrace para Perfetto en camino. | Dar prioridad alta al grupo del compositor. Mirar si nuestro `GROUP_CREATE` ya pasa prioridad. | Media |
| [Panthor, huge pages](https://lkml.iu.edu/2512.1/06125.html) | La MMU de GPU admite 4 KiB y 2 MiB; los desmapeos parciales de páginas grandes son delicados. | Alinear BOs grandes a 2 MiB y mapear en bloque reduce recorridos de MMU. Ojo: choca con ~16 desmapeos/s. | Baja |
| [PanVK, incremental rendering (MR 31941)](https://gitlab.freedesktop.org/mesa/mesa/-/merge_requests/31941) y [heap sparse](https://lists.freedesktop.org/archives/lima/2025-April/001267.html) | El tiler heap crece bajo demanda; si se agota, el render incremental lo salva a costa de pasadas extra. | Mirar contadores de heap y de render incremental en cuadros lentos. | Baja (sin datos nuestros) |
| [Arm: sincronización en Mali](https://developer.arm.com/community/arm-community-blogs/b/mobile-graphics-and-gaming-blog/posts/vulkan-synchronization-how-pipeline-barriers-map-to-mali-gpu-hardware) | Una barrera fragmento→vértice tras un render pass crea una burbuja; usar `vkCmdPipelineBarrier2` con máscaras ajustadas. | Revisar las barreras alrededor de la rotación (`rotated.rs`) y de `shadow::record_back`. | Media |
| [Khronos: wait idle](https://docs.vulkan.org/samples/latest/samples/performance/wait_idle/README.html) | `WaitIdle` crea paradas que las vallas finas evitan. | Confirmar que nada en el camino caliente usa `vkQueueWaitIdle`. | Media |
| [Arm: transaction elimination y AFBC](https://developer.arm.com/community/arm-community-blogs/b/mobile-graphics-and-gaming-blog/posts/new-developer-guide-arm-mali-application-developer-best-practices) | Evitan escrituras de regiones sin cambios y comprimen el framebuffer. Se rompen con usos de imagen incompatibles. | Las superficies de CoreAnimation importadas son lineales, así que AFBC solo aplica a intermedios internos. Mirar si el escaneo MediaTek acepta AFBC. | Baja |
| [Android Frame Pacing / VK_EXT_present_timing](https://developer.android.com/games/develop/vulkan/frame-pacing-extensions) | Un bucle de realimentación con los tiempos reales de presentación evita dobles vsync. | Nuestro presentador ya tiene cola de 2 e hilo a prioridad 92; solo comprobar que no se pierde un vsync por un cuadro justo de más. | Baja |

## Orden propuesto (de más a menos evidencia)

1. **Gobernador de GPU con plazo.** Subir el suelo (p. ej. 1206 MHz) o bloquear a 1400 mientras el
   presentador vea cuadros que pierden vsync, sin tocar los límites térmicos. Es una adición, no
   quita ninguna optimización. Medida de éxito: en YouTube, bajar la fracción del tiempo a 820 MHz
   y subir de ~43 a ~55–60 cambios/s.
2. **A/B de los vaciados** (política 0 frente a 7, ya preparada). Decide si el techo de 34 fps es
   CPU-GPU en serie.
3. **Gobernador de CPU sin sacudidas.** Histéresis y suelo moderado en el dominio donde corre
   `backboardd`, y revisar el A510 que pide 444 MHz con 74 % de carga. Medida de éxito: menos de
   ~30 cambios de frecuencia cada 5 s y menos tiempo de sistema en `backboardd`.
4. **Perfil por selector de `backboardd`** (los contadores `csf_requests` ya existen): saber qué
   llamada se come la mitad de su CPU.
5. **Compilación de pipelines.** Caché persistente en disco y precompilar al arrancar los pipelines
   conocidos de CoreAnimation, si el máximo de 187 ms resulta ser de primer uso.
6. **Prioridad de grupo del compositor** y recuento de grupos frente a ranuras.
7. **Rotación**: solo si se mide que apps en horizontal y vídeo la usan por cuadro.

## Reglas que se mantienen

Sin desactivar optimizaciones existentes (`csf_*`); sin tocar `sync_user_initial` ni la reparación
de coherencia; sin solapar campañas de Codex; criterio de éxito siempre medido en el teléfono, con
captura USB para ver corrupción.

## Qué no se pudo confirmar

- Si el firmware de este Mali entrega prioridad de grupo o cuántas ranuras CSG tiene.
- Si el escaneo MediaTek (OVL/RSZ) acepta AFBC.
- El contenido del PDF de XDC se leyó con PDFKit; el resumen de Panthor sale de las diapositivas, sin cifras de rendimiento.
