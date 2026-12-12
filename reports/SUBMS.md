# Latencia de VBC2 en la RTX 5080

Este ensayo corresponde a la versión 0.2.0 en PC. Para los tiempos de decodificación medidos en Android, ver [prueba de la Legion Tab](LEGION.md).

En la [prueba alternada con NV12](vbc2.json) la mediana de compresión y descompresión bajó **de 3,745 a 0,678 ms**. La media bajó de 3,813 a 0,972 ms. En este banco se alcanzó el objetivo de menos de 1 ms en ambas medidas. El p95 fue 2,347 ms. La mejora depende de la carga de la GPU.

## Comparación directa

Se corrieron cuatro tramos de 60 segundos en orden VBC1, VBC2, VBC2, VBC1 sobre la RTX 5080 con el mismo contenido y el mismo presupuesto. Son 19.800 cuadros por versión, 3040 × 1904 a 165 Hz con un plazo de 6,061 ms. El control es la versión previa del repositorio, con HEVC P1 de baja latencia y ajuste dinámico. En el [ensayo anterior](live.json) esa versión midió 3,931 ms de mediana. La siguiente tabla usa el control vuelto a medir en esta corrida.

| Métrica | VBC1 | VBC2 |
|---|---:|---:|
| Mediana de compresión | 1,714 ms | 0,536 ms |
| Mediana de descompresión | 2,064 ms | 0,144 ms |
| Mediana conjunta | 3,745 ms | 0,678 ms |
| Media conjunta | 3,813 ms | 0,972 ms |
| p95 conjunto | 5,007 ms | 2,347 ms |
| p99 conjunto | 5,532 ms | 3,331 ms |
| Máximo conjunto | 24,022 ms | 9,023 ms |
| Cuadros por debajo de 1 ms | 0 | 13.398 (67,67 %) |
| Duración del códec superior a 6,061 ms | 44 | 4 |
| Final fuera de plazo, incluida la demora de arranque | 111 | 5 |
| Video medio | 150,361 Mbps | 210,496 Mbps |
| Máximo de video en 165 cuadros | 150,998 Mbps | 210,521 Mbps |
| Máximo de enlace estimado en 165 cuadros | 204,454 Mbps | 284,173 Mbps |
| Registro más grande | 247.525 bytes | 353.968 bytes |
| VMAF | 98,595 | 99,007 |
| PSNR de luminancia | 46,874 dB | 44,364 dB |
| SSIM de luminancia | 0,993792 | 0,985140 |

La mediana bajó un 81,9 % y los finales fuera de plazo un 95,5 %. Los percentiles de cada etapa se calculan por separado. Los totales se miden sobre cada par de operaciones del mismo cuadro antes de ordenar las muestras. El códec envió un registro con imagen por intervalo, sin descartes ni repeticiones HOLD. El presupuesto se validó en cada ventana móvil de 165 registros. La estimación de red incorpora el modelo de FEC, relleno y la reserva adicional de 1,5 Mbps.

**Calidad y caudal.** VBC2 gastó aproximadamente un 40 % más de video dentro del techo contratado. VMAF mejoró 0,413 puntos, cerca del máximo de la escala. PSNR y SSIM bajaron. Las primeras imágenes tras un corte y las texturas finas son los puntos débiles del nuevo perfil. Una puntuación VMAF mayor en este clip no demuestra una mejora visual general ni una mayor eficiencia por bit. VBC1 sigue siendo útil cuando importan la fidelidad de píxel y la disponibilidad de cómputo para el juego.

**Variación.** La media de cada minuto VBC2 fue 0,779 y 1,164 ms. Las medianas fueron 0,640 y 0,902 ms. El resultado agregado no garantiza que cada minuto o cada cuadro baje de 1 ms. La primera [medición de desarrollo](vbc2-planar.json) partía de planos YUV separados. En sus dos minutos el p95 cambió de 2,386 a 0,801 ms. La actividad de otras aplicaciones varió durante las pruebas y no se aisló su efecto. Las pruebas con planos separados quedan fuera de la comparación NV12.

## Sensibilidad a la carga de GPU

Una [corrida adicional de 60 s](vbc2-load.json) con NV12 registró también una muestra de utilización global de la RTX por segundo con `nvidia-smi`. La utilización pasó del rango de 2 a 16 % a valores entre 52 y 75 % durante el último tramo. La tabla separa los dos períodos y conserva los cinco segundos de transición dentro del total. Los límites se eligieron después de observar el cambio de carga. El JSON incluye los seis bloques consecutivos de diez segundos. La medición es observacional, con relojes y procesos de Windows sin fijar.

| Tramo | Cuadros | Media | Mediana | p95 | Por debajo de 1 ms |
|---|---:|---:|---:|---:|---:|
| Primeros 40 s | 6.600 | 0,596 ms | 0,572 ms | 0,981 ms | 95,24 % |
| Últimos 15 s | 2.475 | 1,479 ms | 1,414 ms | 2,980 ms | 31,19 % |
| Minuto completo | 9.900 | 0,835 ms | 0,643 ms | 2,025 ms | 77,37 % |

El máximo de este minuto fue 18,381 ms. Hubo cinco finales fuera de plazo. VBC2 puede bajar de 1 ms en una RTX con margen, pero no sostiene ese valor con cualquier carga. Las pruebas breves de prioridad de proceso y cola dedicada no dieron una ventaja consistente. La versión guardada usa la prioridad normal y la primera cola compatible con cómputo.

## Comprobación por contenido

Las [pruebas cortas por escena](vbc2-scenes.json) duraron tres segundos cada una. Se registraron 495 cuadros por escena, sin finales fuera del plazo de 165 Hz. La carga de fondo no se controló, por lo que las diferencias de tiempo entre filas no se pueden atribuir únicamente al contenido. El patrón móvil dio el mayor pico de red estimado de toda la batería, 290,15 Mbps.

| Secuencia | Mediana conjunta | p95 | Pico de enlace | PSNR-Y | VMAF |
|---|---:|---:|---:|---:|---:|
| Mixta, 135 imágenes distintas por segundo | 1,784 ms | 2,883 ms | 276,82 Mbps | 44,57 dB | 98,27 |
| Zoom | 0,591 ms | 0,774 ms | 276,72 Mbps | 44,12 dB | 99,70 |
| Paneo | 0,562 ms | 0,838 ms | 276,92 Mbps | 46,11 dB | 99,85 |
| Patrón móvil | 0,315 ms | 0,459 ms | 290,15 Mbps | 46,57 dB | 98,22 |
| Ruido temporal | 0,593 ms | 0,762 ms | 277,01 Mbps | 18,11 dB | Sin medir |

## Qué entra en el cronómetro

- El origen es un segundo de 165 imágenes nuevas. Hay 55 de zoom sobre la imagen de Superposition, 55 de patrón sintético móvil y 55 de paneo. La secuencia se repite y los cortes se contabilizan. Los cambios de modo se deciden con la imagen actual y su referencia reconstruida. La CLI no consulta el índice del clip para elegir el modo.
- Se precarga la fuente NV12 en GPU. VBC1 mide copia de textura, detección de cortes, NVENC y espera de NVDEC. VBC2 mide conversión a planos, análisis, compresión, reconstrucción del emisor, lectura de bytes comprimidos, comprobación y copia al receptor, reconstrucción con su referencia independiente y conversión a NV12. Se espera la GPU antes de parar el reloj. La muestra no incluye la escritura del registro a disco.
- En VBC2 se cuentan 12.960 cuadros de movimiento, 6.600 de paleta y 240 referencias de coseno. Se decodificó el primer segundo guardado en un proceso separado para comparar los 165 cuadros contra la fuente con FFmpeg. La prueba de reconstrucción adicional lee también las superficies del emisor y exige igualdad binaria. Estas lecturas de comprobación se hacen fuera del ensayo temporizado.
- El control y la prueba son locales. Quedan fuera captura, red, FEC real, tablet, composición y pantalla. La entrada está precargada y el contenido no reproduce una partida completa. A 300 Mbps la mera serialización del registro máximo de VBC2 tarda unos 9,44 ms antes de sobrecargas. El objetivo de 1 ms corresponde solo al servicio del códec en PC.

[Instrucciones para repetir la comparación y preparar la tablet](../VBC2.md)
