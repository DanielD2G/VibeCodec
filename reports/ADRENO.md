# VBC2 v0.2.2 en la Adreno 840

La Legion Tab TB323FU con Android 16 logró **0,966 ms de mediana y 0,981 ms de media** en dos minutos de decodificación local a 3040 × 1904 y 165 Hz. El 58,80 % de los cuadros quedó por debajo de 1 ms. El p95 todavía supera ese umbral.

## Resultados de servicio del receptor

| Medida | [v0.2.1](LEGION.md) | v0.2.2 |
|---|---:|---:|
| Imágenes | 19.800 | 19.800 |
| Mediana | 2,191 ms | 0,966 ms |
| Media | 2,250 ms | 0,981 ms |
| p95 | 2,902 ms | 1,287 ms |
| p99 | 6,174 ms | 1,833 ms |
| Máximo | 10,349 ms | 21,619 ms |
| Menos de 1 ms | 11 (0,056 %) | 11.642 (58,80 %) |
| Más de 6,061 ms de servicio | 232 (1,17 %) | 9 (0,05 %) |
| Fuera de plazo a 165 Hz | 324 (1,64 %) | 19 (0,10 %) |

La mediana bajó un 55,9 % y la media un 56,4 %. El peor cuadro tardó más que en la prueba anterior. La comparación es histórica. En cada versión se agruparon las muestras de dos tramos de 60 segundos. Las medianas nuevas fueron 0,965 y 0,967 ms. Ambos tramos empezaron con la tablet despierta, estado térmico 0 y Clue fuera de la partida. La batería marcaba 38,9 y 39,7 °C respectivamente. Se observó Clue en modo juego durante parte de ambas pruebas. El control de actividad impidió iniciar el segundo minuto de la primera ejecución. Ese minuto se obtuvo en otra ejecución con los mismos archivos y un proceso nuevo. El JSON conserva el indicador de prueba parcial para la primera ejecución. Se incluyen los 9.900 cuadros de cada minuto. Las cargas del sistema pueden variar y no se aisló el efecto de cada optimización.

| Tipo | Cuadros | Mediana anterior | Mediana nueva | p95 nuevo | Menos de 1 ms |
|---|---:|---:|---:|---:|---:|
| Movimiento | 12.960 | 2,367 ms | 1,023 ms | 1,286 ms | 5.623 |
| Paleta | 6.600 | 1,846 ms | 0,829 ms | 1,072 ms | 6.019 |
| Intra | 240 | 4,893 ms | 1,741 ms | 2,002 ms | 0 |

## Qué se midió

La prueba reproduce en RAM una secuencia de un segundo con 55 imágenes de zoom, 55 de patrón móvil y 55 de paneo. Se incluyen ambos cortes, sin descartar ni repetir cuadros dentro de la secuencia. El tiempo de servicio va desde la entrega del registro hasta que el búfer NV12 está listo en GPU. Incluye cabecera, presupuesto, directorio, copia a memoria coherente, preparación de la siguiente lista de comandos, reconstrucción, intercalado UV y espera de finalización. El receptor carece de acceso a registros futuros. La [ruta de Android](../VBC2.md) reutiliza comandos, reduce los cálculos redundantes de la transformada inversa y usa enteros de 16 bits donde el rango lo permite. Su espera activa acotada puede consumir más batería.

Desde el instante previsto de entrega, incluyendo retraso del hilo y trabajo acumulado, se midieron 0,968 ms de mediana, 0,993 ms de media y 1,301 ms de p95. Las cifras excluyen captura, compresión, red, composición y pantalla. Clue usó su propio receptor durante la prueba. No se integró VBC2 en el cliente.

## Calidad y caudal

- El archivo de 26.313.140 bytes coincide por SHA-256 con el de [la prueba anterior](legion.json). La secuencia exacta consume **210,505 Mbps de video y 284,112 Mbps de enlace estimado**, con cabeceras, relleno, paridad y 1,5 Mbps de reserva. Quedan 15,888 Mbps hasta el techo de 300 Mbps. El cálculo corresponde a la ventana móvil de 165 imágenes de este clip repetido. No representa tráfico medido en la red.
- Las 165 huellas NV12 individuales de la tablet coinciden con la traza original de la RTX. La huella acumulada fue `133679ea6cd0078c`. Después de cronometrar cada tramo, el último cuadro se comparó byte por byte con el de calentamiento. También coincidieron las huellas de [otras seis secuencias](legion-compat.json) en la RTX y la tablet. La comparación se refiere a la reconstrucción de VBC2. El códec original ya tenía pérdida.
- Se verificaron también 68.400 posiciones frente a una referencia escalar de interpolación. La prueba de bordes compara en Windows las variantes de 16 y 32 bits, con y sin semáforo de línea de tiempo.

## Reproducción

[Estadísticas completas](adreno.json) · [Muestras, registro y trazas](adreno-samples.zip) · [Compilación del receptor](../VBC2.md)

Para repetir los dos minutos con el mismo material, usá `tools/tablet-vbc2.ps1 -Seconds 60 -Repeat 2` desde la raíz, con el archivo original en `out/nv12/cuts-0.vbc2`. Para recalcular este informe desde el ZIP, extraelo en un directorio nuevo y ejecutá `python tools/tablet_results.py DIRECTORIO/A --completed-only --additional DIRECTORIO/B`. La opción solo admite tramos VBC2 completos con todas sus muestras. La ejecución normal exige todos los tramos solicitados.
