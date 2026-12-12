# VBC1

El reloj es de 165 intervalos por segundo. Un flujo empieza con un IDR y usa cuadros P sin reordenamiento. La capa de video es HEVC Main 8-bit 4:2:0 progresivo, con 3040 × 1904 píxeles visibles. La señal de este NVENC tiene 1920 filas codificadas y recorte de 16 filas. Cada unidad HEVC usa Annex B. Los IDR llevan VPS, SPS y PPS.

## Registros

Cada intervalo contiene una cabecera de 16 bytes de orden little endian y exactamente la cantidad de bytes de carga indicada. No hay relleno en el archivo.

| Offset | Tamaño | Contenido |
|---|---|---|
| 0 | 4 | ASCII `VBC1` |
| 4 | 4 | Secuencia uint32 desde cero |
| 8 | 4 | Tipo uint32. 0 es IDR, 1 es P, 2 es HOLD |
| 12 | 4 | Longitud uint32 en bytes |

HOLD tiene longitud cero y mantiene visible la última superficie. Únicamente se emite por identidad confirmada del contenido o por falta de presupuesto. La telemetría local distingue ambos casos con `skipped`. No se crea un P ficticio. El PTS del intervalo i es `floor(i × 1000000 / 165)` microsegundos. Los lectores de archivos rechazan discontinuidades y longitudes mayores de 2 MiB para admitir también la referencia sin limitador. El emisor VBC1 limita el registro a dos presupuestos medios de video.

## Integración con el host

```cpp
#include "vbc.hpp"

// input es ID3D11Texture2D* NV12 del dispositivo NVIDIA del host.
vibe::Encoder encoder(input, {});
vibe::Stream stream;

// Una vez por intervalo. La textura ya contiene la imagen actual.
auto frame = stream.submit(duplicate, [&](bool idr, uint32_t rate) {
    return encoder.encode(idr, rate);
});
auto header = frame.record.header();
auto bytes = frame.record.payload;
```

Enviar la cabecera y la carga antes de volver a llamar al codificador. La memoria de la carga pertenece a NVENC. `duplicate` significa que el contenido, incluido el cursor, coincide exactamente con la imagen de entrada anterior. Usar `false` si no se sabe. Para una fuente en RAM se puede llamar antes a `stream.observeLuma(plane, pitch)`. El detector muestrea 32 × 16 puntos. Solo anticipa un IDR si el último QP era muy bajo y el cambio medio supera 40 niveles. No se necesita descargar la textura de la GPU.

El controlador observa tamaños y QP anteriores, reparte el margen mediante un mapa de delta QP y ajusta el VBV y la tasa con histéresis. Si dos o más de los últimos 16 intervalos son repeticiones, puede estimar 140 imágenes nuevas por segundo para repartir el presupuesto. El reloj de salida se mantiene en 165. El perfil normal usa P1 y dos motores NVENC. El alternativo `detail` usa P2. El control `baseline` mantiene P1 sin los ajustes propios, codifica cada entrada y conserva cinco referencias en el DPB. Ninguno usa cuadros B ni lookahead. Se consultó la [guía de programación de NVENC](https://docs.nvidia.com/video-technologies/video-codec-sdk/13.0/nvenc-video-encoder-api-prog-guide/index.html) para el modo de baja latencia y la partición entre motores.

### Presupuesto

- Cada ventana móvil de 165 intervalos admite hasta 238.988.000 bits de VBC1. El límite incluye las cabeceras del códec.
- El segundo límite reserva 1,5 Mbps para audio y control y estima los paquetes de video. Usa 1384 bytes útiles, 8 bytes adicionales por imagen, 1534 bytes por paquete completo, paridad de 20 % redondeada hacia arriba con mínimo dos y margen por división de bloques. La estimación excluye retransmisiones y contención Wi-Fi. El transporte real debe validar estos supuestos.
- Un depósito de dos intervalos limita las ráfagas. Si el resultado es demasiado grande se admite un solo reintento intra. Si aún no cabe se conserva la última superficie y el próximo cuadro se fuerza a IDR. Si el primer IDR no cabe, se informa un error. La salida de referencia `baseline` usa el mismo contenedor para comparar y está exenta de estos límites.
- El flujo requiere un reloj externo para transmitir en tiempo real. Un archivo generado a máxima velocidad no impone por sí mismo un límite de tráfico por segundo físico.

### Recepción

El host debe negociar VBC1 con el cliente antes de enviar registros. El transporte conserva la integridad de cada unidad y se ocupa de fragmentación y FEC. Si falta un registro se debe pedir un IDR al host con `stream.requestIDR()`, conservar la imagen actual y reanudar desde el IDR. La cabecera de VBC1 no sustituye a un protocolo de red ni autentica datos.

En PC, `vibe::Decoder::decode(bytes)` recibe la carga validada y devuelve una superficie NV12 en CUDA. Es válido reutilizarla hasta la siguiente imagen nueva. La [API NVDEC](https://docs.nvidia.com/video-technologies/video-codec-sdk/13.0/nvdec-video-decoder-api-prog-guide/index.html) permite indicar fin de imagen y esperar la superficie ya decodificada sin esperar la unidad siguiente.

En la tablet, `RecordReader` y `VibeDecoder` validan el flujo y entregan los datos HEVC al decodificador seleccionado. Para mostrar video en una aplicación, usar la superficie de presentación y `render=true`. La reproducción de bajo retardo se configura con [MediaFormat.KEY_LOW_LATENCY](https://developer.android.com/reference/android/media/MediaFormat#KEY_LOW_LATENCY) y los parámetros Qualcomm. Un paquete HOLD conserva la última imagen sin invocar al hardware. El banco de prueba usa `render=false` para medir la salida de MediaCodec de forma aislada.
