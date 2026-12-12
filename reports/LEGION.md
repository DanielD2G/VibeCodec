# Decodificación en la Legion Tab TB323FU

El 12 de diciembre de 2026, en la tablet física con Android 16, la mediana de servicio del decodificador bajó de **5,751 ms a 2,191 ms** al pasar de VBC1 con HEVC a VBC2 con Vulkan. Eso supone un 61,9 % menos tiempo. La tablet todavía supera el objetivo de 1 ms. Solo 11 cuadros VBC2 de 19.800 bajaron de ese valor.

## Comparación a 3040 × 1904 y 165 Hz

| Servicio del receptor | VBC1 · Qualcomm HEVC | VBC2 · Adreno 840 |
|---|---:|---:|
| Imágenes medidas | 19.800 | 19.800 |
| Media | 5,897 ms | 2,250 ms |
| Mediana | 5,751 ms | 2,191 ms |
| p95 | 7,897 ms | 2,902 ms |
| p99 | 8,607 ms | 6,174 ms |
| Máximo | 14,869 ms | 10,349 ms |
| Duración superior a 6,061 ms | 8.647 (43,67 %) | 232 (1,17 %) |
| Final fuera de plazo respecto al reloj de 165 Hz | 17.266 (87,20 %) | 324 (1,64 %) |

La primera cuenta de plazos compara el tiempo de servicio de cada imagen con 1/165 s. La segunda incluye el tiempo que el hilo tardó en despertar y los retrasos acumulados. Se procesaron todos los cuadros sin descartes. El banco es síncrono y espera un resultado antes de enviar la imagen siguiente. Un reproductor con varias imágenes en vuelo tendría otra distribución de plazos y latencias.

Las medianas por minuto en orden de ejecución fueron 5,729 ms para HEVC, 2,194 y 2,186 ms para VBC2 y 5,775 ms para HEVC. Cada tramo incluyó 9.900 muestras, después de una vuelta de calentamiento. Las estadísticas generales se calcularon con las muestras agrupadas de ambos minutos de cada perfil. La tablet estaba despierta y Android indicó estado térmico 0 al empezar cada tramo.

## Dónde se pierde tiempo en VBC2

| Tipo de imagen | Cantidad | Mediana | p95 | Más de un intervalo |
|---|---:|---:|---:|---:|
| Movimiento | 12.960 | 2,367 ms | 2,945 ms | 198 |
| Paleta | 6.600 | 1,846 ms | 2,244 ms | 4 |
| Referencia intra | 240 | 4,893 ms | 7,941 ms | 30 |

La referencia intra es el modo más lento por cuadro. Movimiento concentra 198 de los 232 cuadros que superaron un intervalo. El p99 de VBC2 sigue apenas por encima de 6,061 ms.

## Método y alcance

- Los dos archivos provienen del [ensayo de PC](SUBMS.md). Cada segundo contiene 55 imágenes de zoom, 55 de patrón móvil y 55 de paneo. Todos los cuadros tienen datos de imagen. El perfil y el techo de enlace son los mismos. Los caudales efectivos son distintos. VBC2 usa más bytes y su calidad varía según la métrica.
- ADB copió los clips antes de empezar. Cada receptor mantuvo el clip en RAM. Se midió desde la entrega local al decodificador hasta disponer del resultado. En VBC1 se incluyeron la solicitud de entrada, la copia, la espera de salida y la liberación sin presentación. Solo desde el envío a MediaCodec hasta obtener la salida, la mediana HEVC fue 5,301 ms. Se usó `c2.qti.hevc.decoder.low_latency`. En VBC2 se incluyeron validación, copia, envío a Vulkan y espera hasta obtener el búfer NV12.
- Las rutas usan API y tipos de superficie distintos. Los datos reflejan estos dos receptores en este banco. No miden la latencia de una partida en Clue. No se incluyeron captura, compresión en PC, red, composición ni pantalla. Tampoco se fijaron frecuencias ni se forzó la frecuencia física del panel.
- Se corrigió el cálculo de coordenadas al cruzar el borde inferior de la imagen en Adreno. Con el mismo archivo, las 165 huellas individuales de la RTX y la tablet coincidieron. La huella acumulada del clip principal fue `133679ea6cd0078c` en ambos tramos. El receptor comparte luminancia entre la referencia y la salida NV12. La inicialización de HEVC se corrigió entregando a MediaCodec sus parámetros de configuración en un búfer directo.
- Las [seis verificaciones complementarias](legion-compat.json) también coincidieron en ambas GPU. Incluyen imagen mixta, ruido, paneo, patrón, zoom y una nueva compresión de la secuencia principal. Estas pruebas de compatibilidad quedan fuera de las cifras de rendimiento.

## Reproducibilidad

[Resultados agregados](legion.json) · [Muestras por cuadro y log](legion-samples.zip) · [Instrucciones de compilación y ejecución](../VBC2.md)

El analizador `tools/tablet_results.py` comprueba los índices, el número de muestras, la huella del clip reconstruido y los contadores del receptor. Para recalcular el resultado se puede extraer el ZIP en una carpeta nueva y pasar esa carpeta como argumento al analizador. Los archivos temporales de ADB se retiraron al terminar. No se instaló ninguna aplicación.
