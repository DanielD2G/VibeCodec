# VBC2 · códec de cómputo para 3040 × 1904 a 165 Hz

VBC2 usa Vulkan 1.1 en la RTX y comparte el código de reconstrucción con Android ARM64. Es un formato experimental propio de 8 bits, SDR BT.709, 4:2:0. Tanto la entrada como la salida son NV12 compacto, 8.682.240 bytes por imagen. El interior usa tres planos contiguos Y, U y V. Las dos conversiones se ejecutan en GPU. El perfil VBC1 con HEVC sigue disponible por separado.

## Probar en Windows

Desde la raíz del repositorio se necesita MSYS2 UCRT64 en `C:\msys64`, GCC C++20, CMake, Ninja, Python 3.10 o posterior y un controlador NVIDIA con Vulkan y memoria local visible para la CPU. Para medir calidad se usa FFmpeg con PSNR, SSIM y, con `--vmaf`, libvmaf. Se puede definir `FFMPEG` para elegir el ejecutable.

```powershell
.\tools\build-vbc2.ps1
$python = 'C:\msys64\ucrt64\bin\python.exe'
& $python tests\vbc2_roundtrip.py
& $python tools\vbc2.py --scenes pattern noise --seconds 3 --runs 1 --vmaf
```

El script obtiene los paquetes fijados de MSYS2 en `build/vk/`, comprueba sus SHA-256 y compila los doce programas de GPU. Valida los módulos con `spirv-val` y ejecuta CTest. Los paquetes se extraen dentro del proyecto. El proceso no instala un controlador ni cambia ajustes del sistema.

### Comprimir y descomprimir archivos

```powershell
.\build\vbc2.exe pack entrada.nv12 clip.vbc2
.\build\vbc2.exe decode clip.vbc2 salida.nv12
.\build\vbc2check.exe clip.vbc2 0
```

`pack` reutiliza un único búfer. `decode` reconstruye desde el archivo en un receptor independiente. Ambos aceptan secuencias largas. Usá archivos de destino nuevos. El verificador admite hasta 256 cuadros, calcula una huella de todas las superficies devueltas y, si el número de segundos es positivo, mide la decodificación a 165 Hz.

`vbc2 encode entrada.nv12 prefijo` genera `.vbc2`, `.csv` y `.nv12` y comprueba por cuadro que la imagen reconstruida del emisor coincida byte a byte con el receptor. El comando `vbc2 live entrada.nv12 prefijo 60` mide 60 vueltas temporizadas y guarda la primera vuelta comprimida. Ambos precargan entre 1 y 256 imágenes en la GPU. Con 165 cuadros se requieren unos 1,43 GB solo para la fuente.

### Comparar con VBC1

```powershell
& $python tools\vbc2.py --compare --seconds 60 --image C:\ruta\sp1.png --vmaf
& $python tools\vbc2.py --scenes mixed zoom pan pattern noise --seconds 3 --runs 1 --image C:\ruta\sp1.png --vmaf --out out\escenas
```

El primer comando genera un segundo de prueba con tres segmentos de 55 cuadros y ejecuta VBC1, VBC2, VBC2, VBC1. La foto original de Superposition se identifica por SHA-256 en el informe y queda fuera de Git. Otra imagen permite repetir el procedimiento con contenido diferente. Los CSV completos, los clips y el JSON quedan en `out/nv12/`. Se pueden recalcular las métricas con `--analyze` sobre el mismo directorio y con la misma imagen.

### Dejar lista la Legion Tab TB323FU

```powershell
.\tools\build-vbc2-android.ps1
.\tools\tablet-vbc2.ps1 -DryRun
.\tools\tablet-vbc2.ps1 -Seconds 120
```

El primer script usa el NDK indicado mediante `-Ndk` o `ANDROID_NDK_HOME`. Si no está definido, descarga el NDK r29 de Google, verifica su SHA-256 y extrae la cadena LLVM en `build/`. El ejecutable ARM64 requiere Android API 31 o superior y Vulkan. La prueba usa por defecto `out/nv12/cuts-0.vbc2`. Se puede elegir otro con `-Clip`.

Con `-DryRun` solo se ejecuta el receptor de Windows. El último comando corresponde a la tablet conectada, con ADB autorizado. Verifica el modelo, comprueba que no esté corriendo una sesión de Clue en primer plano y copia un ejecutable, cuatro módulos SPIR-V y el clip a un directorio temporal. El calentamiento lee todas las imágenes de vuelta y compara su huella acumulada con la RTX. Si coincide, mide entrega de bytes a superficie NV12 disponible, sin lectura de píxeles en las vueltas cronometradas. Guarda un log en `out/` y retira los archivos de la tablet. No instala APK. La huella es una prueba de consistencia, sin valor criptográfico. El ensayo en el dispositivo sigue pendiente.

## API y formato

La biblioteca estática `vbc2_codec` expone [Encoder y Decoder](compute/codec.hpp) junto al [motor Vulkan](compute/engine.hpp). Un hilo es dueño del motor. `open(path)` carga los módulos y `open(path, true)` crea solo el receptor. `upload(nv12)` crea una entrada residente y `update` la reutiliza. La vista de bytes devuelta por `encode` caduca al iniciar el siguiente encode en el mismo motor. `Decoder::receive` valida una imagen completa y espera la finalización en GPU. `outputNV12()` devuelve el búfer dentro del dispositivo Vulkan del motor hasta la próxima recepción. `download` lo copia a memoria del host.

Cada registro consta de cuatro enteros de 32 bits little-endian y la carga. La cabecera contiene los cuatro bytes ASCII `VBC2`, el índice desde cero, el tipo y la cantidad de bytes siguientes. No hay audio, reloj de transporte ni reordenamiento. Cada registro representa una imagen nueva. Se rechazan el primer cuadro predictivo, los saltos de secuencia, directorios fuera de rango, entradas truncadas y excesos de presupuesto. Tras una pérdida, esta versión exige iniciar una secuencia nueva con una referencia completa y reiniciar ambos extremos. El formato presupone registros íntegros. Una integración con red necesita comprobar integridad y gestionar la recuperación.

| Tipo | Construcción |
|---|---|
| 3 · Movimiento | 5.700 teselas de 32 × 32, búsqueda jerárquica, vectores vecinos y corrección local en octavos de píxel. Interpolación cúbica entera y residuos Hadamard de 4 × 4. |
| 4 · Paleta | Imagen independiente. Color sólido en el directorio o cuatro niveles por plano, dos bits de modo por bloque de 4 × 4 y máscaras de cero, uno o dos bits por píxel. |
| 5 · Intra | Imagen independiente. Transformada entera de coseno de 16 × 16. Seis medias por tesela y coeficientes dispersos según el presupuesto. |

Las teselas de la última fila solo escriben el área visible. Cada carga empieza por cuatro palabras de 32 bits. La primera cuenta las palabras de datos después del directorio. Para movimiento e intra, las siguientes describen umbral, cantidad de coeficientes altos y presupuesto intra. En paleta son cero. El directorio ocupa una, dos o tres palabras por tesela para paleta, movimiento o intra. Las entradas de movimiento guardan dos componentes de 16 bits con signo y un par desplazamiento/cantidad de 16 bits cada uno. En intra el desplazamiento usa 17 bits y la cantidad 15, después de dos palabras para las medias. Los desplazamientos se miden en palabras desde el final del directorio. Cada token de 16 bits contiene un índice de 11 bits, signo y magnitud logarítmica de cuatro bits. Los empates de magnitud pueden distribuirse de forma distinta según el orden de ejecución de la GPU. Los mismos bytes deben generar la misma reconstrucción.

El emisor reconstruye desde sus propios bytes antes de codificar el siguiente cuadro. El receptor mantiene dos superficies distintas y solo recibe el registro comprimido. La selección de modo puede probar más de una vía en un corte. Ese costo entra en el tiempo medido. Los filtros no usan cuadros futuros. El coste de una escena con mucho movimiento y detalle impredecible puede ser una pérdida visible de textura.

## Control de caudal

El modelo de enlace cuenta cabeceras, relleno del último paquete, FEC del 20 %, un mínimo de dos paquetes de paridad, redondeo por bloques y una reserva adicional de 1,5 Mbps. Usa 1.384 bytes de datos por paquete y 1.534 bytes de coste estimado. El emisor recupera 146 paquetes por intervalo y reserva como máximo otros 170 para ráfagas. El presupuesto de intra se ajusta antes de codificar. La comprobación final mantiene los techos de 238,988 Mbps de video y 300 Mbps de enlace en cada ventana móvil de 165 cuadros. No hay instrucciones HOLD en VBC2.

Una referencia grande puede ocupar más de un intervalo de transmisión en un enlace al límite. La ventana de un segundo acota el caudal, sin garantizar el tiempo de tránsito de un paquete ni la latencia de pantalla. El banco excluye captura, subida inicial de las imágenes, red, presentación y carga de un juego real. Para integrar ClueHost y Clue hacen falta negociación, interoperabilidad de superficies, transporte y presentación. VBC2 usa los núcleos de cómputo de la GPU y puede competir con el juego. La alternativa VBC1 sigue usando NVENC y NVDEC o MediaCodec.
