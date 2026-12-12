# Resultados del 12 de diciembre de 2026

Este informe conserva la primera medición en PC. La [comparación posterior en la Legion](LEGION.md) cubre la decodificación local de VBC1 y VBC2.

El banco compara **la misma RTX 5080** con dos políticas HEVC. El control aproxima los parámetros de ClueHost y corre dentro de este repositorio. Los resultados cuantifican el trabajo del códec en PC. No equivalen a ejecutar ClueHost ni a medir la cadena completa hasta la Legion.

## Configuración elegida

Los registros locales `clue-docs/notes/client-host-comparison-2026-12-10.md`, `client-host-comparison-round2-2026-12-10.md` y el registro negociado de la prueba HEVC de ClueHost indican 3040 × 1904 a 165 Hz, SDR Rec.709, preferencia HEVC, 300.000 kbps solicitados y 238.988 kbps de video tras reservas. El presupuesto medio de video es de unos 181.052 bytes por imagen. Un intervalo dura 6,06 ms.

En `clue/measurements/2026-11-08-tb323fu-av1-bitrate.md`, a 120 fps y 300 Mbps, la Legion Tab TB323FU obtuvo una mediana de decodificación HEVC de 2,99 ms frente a 3,38 ms de AV1. El p95 fue de 6,42 frente a 9,40 ms en ruido. Esas cifras anteriores justifican explorar HEVC y no se mezclan con los resultados nuevos. En `2026-12-02-tb323fu-queue-present.md` el tramo de SurfaceFlinger ya consumía 10,50 ms a 165 Hz en esa configuración. Un códec no puede garantizar una latencia física nula.

## Codificación y decodificación juntas a 165 Hz

El [ensayo en tiempo real](live.json) alternó cuatro tramos de 60 s en orden A-B-B-A, con 19.800 imágenes nuevas por perfil. Cada segundo contiene 55 imágenes de zoom, 55 de patrón móvil y 55 de paneo. Se midió el tiempo desde la copia entre texturas Direct3D hasta obtener la superficie NV12 de NVDEC en la misma RTX. Para este ensayo VBC1 incluye la detección de cortes con 512 muestras de la luminancia ya disponible en RAM. Se ejecuta de a una imagen, sin mantener una cola de cuadros futuros.

| Métrica | HEVC P1 de referencia | VibeCodec |
|---|---:|---:|
| NVENC mediana | 1,716 ms | 1,702 ms |
| NVDEC mediana | 2,276 ms | 2,183 ms |
| Total mediana | 4,030 ms | 3,931 ms |
| Total p95 | 4,910 ms | 4,967 ms |
| Total p99 | 5,357 ms | 5,436 ms |
| Total máximo | 8,647 ms | 7,217 ms |
| Servicio superior a 6,06 ms | 146 | 57 |
| Final fuera de plazo, incluida la demora de arranque de cada intervalo | 177 (0,894 %) | 89 (0,449 %) |
| De los anteriores, en cambios de escena | 157 | 85 |
| Mayor registro | 510.659 B | 247.525 B |
| Video medio | 142,60 Mbps | 150,36 Mbps |
| PSNR-Y de la primera vuelta | 46,503 dB | 46,874 dB |
| SSIM-Y de la primera vuelta | 0,993545 | 0,993792 |
| VMAF de la primera vuelta | 98,448 | 98,595 |

En esta secuencia hubo un **49,7 % menos de finales fuera de plazo** y ningún descarte por presupuesto. La mejora se concentró en los cortes. La mediana conjunta bajó 0,10 ms y el p99 subió 0,08 ms. La media de codificación subió de 1,704 a 1,711 ms. No hay una aceleración uniforme. La calidad subió ligeramente con un consumo medio mayor dentro del mismo techo. Solo se guardó la primera vuelta de cada tramo para evaluar calidad. Los tiempos se midieron durante los cuatro tramos completos.

Los resultados cambian con la frecuencia de la GPU, la carga del equipo y el temporizador de Windows. No se fijaron relojes ni se cambiaron configuraciones. Hay tres transiciones por segundo y se reutiliza una secuencia corta. La métrica de plazo no cuenta presentaciones reales en la pantalla.

## Cinco cargas con la GPU residente

Ryzen 7 9850X3D, RTX 5080, controlador 621.47, Windows, NVENC P1 con dos motores, un solo paso y sin B ni lookahead. Cada perfil procesa 4 corridas alternadas × 5 vueltas × 165 intervalos por escena, 3300 intervalos por fila y perfil. Hay una sesión de calentamiento separada. Se mide con reloj de alta resolución desde la copia de textura en GPU hasta obtener el bitstream. Se mide NVDEC en otra pasada desde la entrega de una unidad completa hasta la superficie CUDA decodificada y verificada. No hay captura, presentación ni transmisión.

Cada celda comparativa muestra **referencia → VibeCodec**. La media incluye HOLD. En las otras cuatro escenas todos los intervalos entran al hardware.

| Escena | Codificación media, ms | NVDEC media, ms | Video medio, Mbps | Máximo de enlace estimado VBC1, Mbps |
|---|---:|---:|---:|---:|
| 135 imágenes nuevas y 30 repeticiones | 1,398 → 1,195 | 1,456 → 1,368 | 171,74 → 182,35 | 270,44 |
| Zoom | 1,485 → 1,481 | 1,515 → 1,505 | 188,78 → 175,21 | 252,52 |
| Paneo | 1,281 → 1,294 | 1,215 → 1,216 | 91,72 → 97,96 | 136,23 |
| Patrón móvil | 1,517 → 1,532 | 1,395 → 1,407 | 130,09 → 132,08 | 179,84 |
| Ruido | 1,263 → 1,278 | 1,367 → 1,305 | 229,81 → 208,82 | 287,71 |

- **Repeticiones.** El ahorro medio de 14,5 % al codificar y 6,1 % al decodificar aparece cuando la entrada trae duplicados exactos. En esa escena, cada imagen nueva de VibeCodec costó 1,461 ms en NVENC y 1,672 ms en NVDEC. El p95 por intervalo también subió. La prueba anterior de Superposition a unos 135 fps registraba **cero** repeticiones de relleno en ClueHost y Rubylight. Por eso no se extrapola este ahorro al juego. La identidad de cuadros se verificó al precargar el material. El modo de consola paga además el costo de comparar y subir la imagen.
- **Cuadros nuevos.** Las diferencias pequeñas de tiempo pueden deberse a variación del equipo. El cambio más claro se da en el tamaño máximo por cuadro. En el paneo se redujo de 615.871 a 232.438 bytes y en ruido de 694.308 a 215.342 bytes.
- **Tasa.** Ningún intervalo se descartó por presupuesto. El mayor volumen de VBC1 en cualquier ventana de 165 intervalos fue 213,496 Mbit. El modelo de enlace suma hasta 287,708 Mbit con paridad, relleno y reservas. Es una proyección al ritmo nominal. No mide paquetes reales ni garantiza la ocupación de Wi-Fi. El control sin limitador alcanza 320,31 Mbps bajo el mismo modelo conservador. No contradice los 289,9 Mbps observados antes en otra carga y con otro método.

## Calidad después de decodificar

Se reconstruyó la primera vuelta de 165 imágenes de cada escena, se expandieron los HOLD y se compararon con el NV12 original, con el mismo rango limitado y matriz BT.709. PSNR-Y y SSIM-Y describen luminancia. VMAF usa el modelo predeterminado de FFmpeg. El ruido sirve para estrés de tasa y se excluyó de VMAF.

| Escena | PSNR-Y, dB | SSIM-Y | VMAF |
|---|---:|---:|---:|
| Con repeticiones | 50,515 → 50,695 | 0,994897 → 0,995067 | 98,679 → 98,683 |
| Zoom | 50,495 → 50,575 | 0,994863 → 0,994934 | 99,889 → 99,904 |
| Paneo | 52,424 → 52,867 | 0,996941 → 0,997165 | 99,929 → 99,929 |
| Patrón móvil | 45,290 → 46,348 | 0,995325 → 0,996195 | 96,932 → 97,233 |
| Ruido | 18,879 → 18,873 | 0,067205 → 0,066020 | — |

El límite es común. Los bits efectivamente gastados difieren. En el patrón, por ejemplo, la vuelta comparada usa 128,08 y 131,69 Mbps respectivamente. La diferencia de VMAF llega a 0,30 puntos. No demuestra una mejora visible general. El zoom y el paneo usan una sola imagen local de Superposition animada de manera determinista. Queda pendiente validar con juego en vivo y la tablet.

## Reproducción

La fuente local de las mediciones fotográficas fue `scene/sp1.png` del banco del 10 de diciembre. Su SHA-256 está en [gpu.json](gpu.json). Se omiten capturas y videos del repositorio. Para repetir con otra imagen, indicar su ruta en `$foto`. Los escenarios de patrón y ruido se generan localmente sin foto. Los resultados completos contienen medianas, p95, p99, máximos, contadores y tasas de cada clip.

```powershell
$python = 'C:\msys64\ucrt64\bin\python.exe'
& $python tools\bench.py --image $foto --scenes mixed zoom pan pattern noise --frames 165 --loops 5 --runs 4 --vmaf
& $python tools\live.py --image $foto --seconds 60 --vmaf
```
