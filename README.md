# VibeCodec

Códec experimental para la RTX 5080 y la Lenovo Legion Tab TB323FU. Ambos perfiles trabajan a **3040 × 1904, 165 Hz, SDR BT.709, NV12 de 8 bits** con un presupuesto de enlace de 300 Mbps.

## VBC2 · Vulkan

En la [comparación directa de 19.800 cuadros por perfil](reports/SUBMS.md), la mediana conjunta de compresión y descompresión en PC bajó de **3,745 a 0,678 ms**. La media fue de 0,972 ms y el p95 de 2,347 ms. El 67,67 % de los cuadros quedó por debajo de 1 ms. El pico estimado en una ventana de un segundo fue 284,17 Mbps. Mejoró VMAF y bajaron PSNR y SSIM. El rendimiento varía con la carga de la GPU.

VBC2 usa movimiento, residuos, paletas y referencias independientes en Vulkan. La entrada y la salida de la medición son superficies NV12 residentes en GPU. Se incluyen las conversiones de plano, la entrega de los bytes y la espera de ambas etapas. Quedan fuera captura, transporte y pantalla. La [prueba en la Legion](reports/LEGION.md) mide por separado la decodificación en la Adreno 840 y el decodificador HEVC de Qualcomm.

En la [Legion Tab con la ruta optimizada de Adreno](reports/ADRENO.md), la mediana bajó de **2,191 a 0,966 ms** y la media de 2,250 a 0,981 ms. El p95 fue 1,287 ms. De 19.800 cuadros, 11.642 quedaron por debajo de 1 ms y 19 terminaron fuera de plazo a 165 Hz. El peor caso alcanzó 21,619 ms. Los mismos bytes produjeron las mismas huellas de imagen. Clue estuvo activo durante parte de ambas pruebas nuevas. El receptor se midió por separado.

```powershell
.\tools\build-vbc2.ps1
C:\msys64\ucrt64\bin\python.exe tests\vbc2_roundtrip.py
.\build\vbc2.exe pack entrada.nv12 video.vbc2
.\build\vbc2.exe decode video.vbc2 reconstruido.nv12
```

[Formato, API, benchmark y prueba de tablet VBC2](VBC2.md) · [Mediciones en JSON](reports/vbc2.json)

## VBC1 · HEVC

El formato propio VBC1 combina video HEVC Main de baja latencia, control de tasa por cuadro y una instrucción para conservar la última imagen.

La biblioteca C++ consume una textura Direct3D 11. La salida se puede decodificar en la RTX con NVDEC o entregar al módulo Java para MediaCodec. El proyecto es independiente de Clue y ClueHost. Para usarlos en una sesión de juego todavía hace falta negociar VBC1 en ambos extremos e integrar el transporte. Ningún servicio del equipo se reemplaza.

[Resultados y límites](reports/RESULTADOS.md) · [Formato y API](FORMAT.md) · [Resultados por escena](reports/gpu.json)

En la [prueba a 165 Hz](reports/live.json) la mediana de codificación y decodificación juntas en la RTX fue de 3,93 ms. Hubo 89 finales fuera de plazo en 19.800 cuadros, frente a 177 con HEVC P1 de referencia. El p99 aumentó de 5,36 a 5,44 ms. Estas medidas excluyen captura, red y pantalla.

### Probar VBC1 en este PC

Desde PowerShell, en la raíz del repositorio, con MSYS2 UCRT64, CMake, Ninja, GCC con C++20, Python 3.10 o posterior y un controlador NVIDIA compatible con NVENC 13.0. El script detecta el MSYS2 local. Para las mediciones se necesita FFmpeg con NVDEC, PSNR y SSIM. Se puede indicar su ruta en la variable de entorno `FFMPEG`. El equipo de desarrollo también tiene libvmaf.

```powershell
.\tools\build.ps1
C:\msys64\ucrt64\bin\python.exe tests\roundtrip.py
C:\msys64\ucrt64\bin\python.exe tools\bench.py --scenes pattern noise --vmaf
.\build\vibedecode.exe out\pattern-vibe-0.vbc out\check.csv 3
```

El banco escribe los datos en `out/`. Los archivos VBC guardan la primera vuelta completa. Los CSV incluyen todas las vueltas. Los archivos HEVC contienen solo las imágenes codificadas, sin la duración de las repeticiones. El ejecutable de medición precarga de 1 a 256 imágenes NV12 en la GPU. Con 165 imágenes usa aproximadamente 1,43 GB de datos de origen, más los recursos del controlador.

### Comprimir y reconstruir un archivo VBC1

El modo `encode` lee NV12 sin contenedor por la entrada estándar y entrega VBC1 por la salida. Cada imagen ocupa 8.682.240 bytes. Para preservar el flujo binario en Windows, este ejemplo usa la redirección de Python desde PowerShell. Se presupone que existe `entrada.nv12`.

```powershell
$python = "C:\msys64\ucrt64\bin\python.exe"
& $python -c "import subprocess as s; s.run(['build/vibecodec.exe','encode'],stdin=open('entrada.nv12','rb'),stdout=open('video.vbc','wb'),check=True)"
& $python tools\vbc.py video.vbc reconstruido.nv12
```

El lector de referencia crea archivos temporales para reconstruir todos los cuadros, incluidas las repeticiones. Acepta `--cpu` para contrastar con el decodificador de software. Para tiempo real hay que usar las clases C++ o Java. Las mediciones con texturas residentes excluyen el costo de entrada por consola.

### Probar VBC1 en la tablet

Hay un banco sin APK. Requiere Java 17 o posterior y ADB. El script de compilación usa Android 35 y Build Tools 36.0.0 de `ANDROID_HOME`. Si la variable está vacía obtiene dos paquetes oficiales de Google, verifica SHA-256 y los extrae en `build/sdk/`. No modifica el SDK del sistema.

```powershell
.\tools\build-android.ps1
.\tools\tablet.ps1 -Scene pattern -DryRun
.\tools\tablet.ps1 -Scene pattern -Seconds 120
```

La prueba local lee y valida el par de archivos. Sin `-DryRun`, con la Legion conectada y autorizada, ejecuta cuatro tramos A-B-B-A de 120 s cada uno, con subida a un directorio temporal único de la tablet. Selecciona `c2.qti.hevc.decoder.low_latency` y rechaza un decodificador de software. Guarda el resultado en `out/tablet-*.txt` y retira los archivos de prueba. No instala aplicaciones, no cambia ajustes y no captura la pantalla. En este equipo también se dejaron preparados `mixed`, `zoom`, `pan` y `noise`.

El banco mide desde el envío a MediaCodec hasta la salida disponible y el servicio por intervalo. Descarta la salida después de medirla. Para medir la presentación hacen falta una superficie visible, el transporte, un reloj sincronizado y trazas de SurfaceFlinger.

## Dependencias

Los cinco encabezados de [nv-codec-headers](https://github.com/FFmpeg/nv-codec-headers/tree/33a9ede8d9914299d9262539c576a15bd0a19621/include/ffnvcodec) se conservan en `third_party/` con sus avisos de licencia originales. Los controladores, FFmpeg, el SDK Android y el material de prueba local se mantienen fuera de Git.
