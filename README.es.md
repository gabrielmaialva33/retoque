<div align="center">

<img src="docs/images/retoque-header.svg" width="100%" alt="Retoque: DLSS 5 Neural Rendering para juegos de PC. Un pequeño paisaje dibujado con píxeles gruesos de un lado y retocado del otro.">

<p>
  <a href="https://github.com/gabrielmaialva33/retoque/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/gabrielmaialva33/retoque?filter=retoque-v*&style=flat-square&label=release&labelColor=1C2026&color=F0A845&logo=github&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/actions/workflows/nr-tests.yml"><img alt="Tests" src="https://img.shields.io/github/actions/workflow/status/gabrielmaialva33/retoque/nr-tests.yml?branch=dlss-neural-rendering&style=flat-square&label=tests&labelColor=1C2026&logo=githubactions&logoColor=white"></a>
  <a href="#inicio-rápido"><img alt="Linux and Windows" src="https://img.shields.io/badge/platform-Linux_%7C_Windows-4ADE80?style=flat-square&labelColor=1C2026&logo=linux&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-es"><img alt="D3D12, D3D11 and Vulkan" src="https://img.shields.io/badge/API-D3D12_%7C_D3D11_%7C_Vulkan-404959?style=flat-square&labelColor=1C2026"></a>
  <a href="#requisitos"><img alt="NVIDIA RTX" src="https://img.shields.io/badge/GPU-NVIDIA_RTX-76B900?style=flat-square&labelColor=1C2026&logo=nvidia&logoColor=white"></a>
  <a href="LICENSE"><img alt="GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-8E97A4?style=flat-square&labelColor=1C2026"></a>
  <a href="https://github.com/optiscaler/OptiScaler"><img alt="Built on OptiScaler" src="https://img.shields.io/badge/built_on-OptiScaler-5865F2?style=flat-square&labelColor=1C2026&logo=github&logoColor=white"></a>
</p>

<p>
  <a href="README.md">English</a> · <a href="README.pt-BR.md">Português (Brasil)</a> · <b>Español</b> · <a href="README.zh-CN.md">简体中文</a>
</p>

<p>
  <sub>Esta es una traducción del <a href="README.md">README en inglés</a> (2026-12-19). Si difieren, la versión en inglés es la correcta.</sub>
</p>

**Libre y de código abierto** · 📖 **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki/Home-es)** ·
⬇️ **[Descargar](https://github.com/gabrielmaialva33/retoque/releases/latest)** ·
🧪 **[Nightly](https://github.com/gabrielmaialva33/retoque/releases/tag/nightly)**

> Retoque ejecuta el modelo DLSS 5 Neural Rendering de NVIDIA sobre la imagen de un juego, en juegos que nunca lo
> incluyeron. Una DLL proxy entre el juego y la API gráfica, sin parchear el juego, y una aplicación de escritorio que
> encuentra tus juegos y lo instala en cada uno.

<img src="docs/images/retoque-app-library.png" width="88%" alt="La biblioteca de la aplicación Retoque en Linux: la cabecera con la RTX 4090, un cuadro de búsqueda, los controles 'Needs attention', 'Installed only', 'Add folder…' y 'Your folders', y una cuadrícula de portadas de juegos bajo 'With Retoque 12'.">

</div>

> [!IMPORTANT]
> **La aplicación y los paquetes para juegos no incluyen `nvngx_dlssnr.dll`.** Importa tu propio modelo o confirma
> una descarga comunitaria separada cuando la aplicación de escritorio la ofrezca ([requisitos](#requisitos)).
> Retoque usa una función de NGX no documentada y NVIDIA no le da soporte.

> [!CAUTION]
> **No lo uses con juegos en línea.** Como cualquier DLL proxy, puede activar el software antitrampas y provocar el
> bloqueo de una cuenta. Retoque es gratuito, y este repositorio es su único hogar: no hay sitio web, página en
> tiendas ni versión de pago.

## Contenido

- [Resumen](#resumen)
- [Inicio rápido](#inicio-rápido)
- [Cómo funciona](#cómo-funciona)
- [La aplicación de escritorio](#la-aplicación-de-escritorio)
- [Requisitos](#requisitos)
- [Documentación](#documentación)
- [Para mantenedores](#para-mantenedores)
- [Créditos](#créditos)
- [Licencia](#licencia)

## Resumen

<table>
<tr>
<td width="33%" valign="top">

### 🎨 Rutas de Neural Rendering

El modelo se ejecuta después del escalador del juego en **D3D12** y **Vulkan**, en juegos **D3D11** a través de un
puente de D3D11 a D3D12, y **en el momento de la presentación** para juegos sin escalador, emuladores incluidos.

</td>
<td width="33%" valign="top">

### 🐧 Linux y Proton primero

Retoque puede omitir los hooks de Vulkan, dirigir el overlay a través de D3D y coordinarse con DLSS-G bajo
vkd3d-proton. Consulta las [pruebas fechadas en juegos](docs/games.md) para ver los resultados en Proton y en Windows
nativo.

</td>
<td width="33%" valign="top">

### 🖼️ El color propio del juego

Composición al estilo de RenoDX, un punto blanco tomado de la propia exposición del juego y recuperación opcional de
altas luces. Con intensidad cero, el fotograma vuelve **bit a bit**.

</td>
</tr>
<tr>
<td valign="top">

### ⚡ Un coste que puedes medir

Escala de trabajo, compresión periférica y cadencia del modelo. En D3D12, mide el tiempo de GPU de NR y perfila los
grupos de kernels; el asesor experimental sugiere la primera combinación de escala y cadencia que cumple sus
objetivos de tiempo del fotograma base, si la hay.

</td>
<td valign="top">

### 🎞️ Compatible con la generación de fotogramas

La pasada se ejecuta antes de que la generación de fotogramas vea el fotograma. Las opciones incluyen un desbloqueo
experimental de DLSS-G Multi Frame Generation en RTX 40, movimiento sintetizado para juegos sin vectores de
movimiento e interpolación LSFG a través de FSR-FG en D3D12 y en el puente D3D11.

</td>
<td valign="top">

### 🧰 Una aplicación de escritorio

Encuentra tus juegos (Steam, Heroic, Lutris, Epic, GOG y tus carpetas) e instala, actualiza y elimina Retoque.
Revisa los cambios en el juego antes de aplicarlos; las instalaciones y los cambios de configuración se bloquean
mientras el juego está en ejecución.

</td>
</tr>
</table>

| | |
|---|---|
| **Empieza con** | La aplicación de escritorio: `Retoque-Setup-<version>.exe` en Windows, `retoque-app-<version>-linux-x64.tar.gz` en Linux |
| **Se carga como** | Una DLL proxy junto al ejecutable del juego (`dxgi.dll` por defecto), con su `OptiScaler.ini` |
| **El modelo** | No incluido. El **310.9.16** original de NVIDIA requiere Blackwell; las RTX 20/30/40 necesitan una compilación compatible. El preset 2 selecciona los pesos de octubre |
| **Teclas en el juego** | **Home** abre el menú; `[DlssNr] ToggleKey=0x76` hace que **F7** active y desactive la pasada (sin tecla por defecto) |
| **Proton** | Opciones de lanzamiento de Steam `WINEDLLOVERRIDES="dxgi=n,b" %command%`; la pestaña **Overview** (Resumen) de la aplicación muestra qué configurar |
| **Deshacer** | La aplicación y los instaladores por script registran los cambios en `.retoque/receipt.txt` y guardan copias de seguridad en `.retoque/backup/`; la desinstalación conserva las ediciones posteriores. En una instalación manual, restaura tus propias copias de seguridad |

## Inicio rápido

1. Descarga la aplicación desde la [última versión](https://github.com/gabrielmaialva33/retoque/releases/latest).
   **Windows:** ejecuta `Retoque-Setup-<version>.exe` (se instala para tu usuario, sin derechos de administrador).
   **Linux:** extrae `retoque-app-<version>-linux-x64.tar.gz` y ejecuta `retoque-app`.
2. Cierra el juego. El instalador de Windows incluye los archivos de Retoque para el juego. En Linux, si faltan los
   archivos, haz clic en **Retoque files** (archivos de Retoque) en la parte inferior de la ventana, elige
   **Download release…** (descargar versión) y confirma, o selecciona una carpeta local.
3. Selecciona el juego y haz clic en **Install and optimize…** (instalar y optimizar). Si se ofrece, revisa por
   separado la descarga opcional del modelo comunitario. Comprueba que Neural Rendering está activado en el plan de
   instalación y luego confirma.
4. Si todavía necesitas un modelo, consulta [Requisitos](#requisitos). En Proton, sigue las instrucciones de
   lanzamiento de **Overview**. Inicia el juego y pulsa **Home** con el INI de la versión, o tu tecla de menú actual si
   conservaste tu INI.

Haz una copia de seguridad de la carpeta del juego antes de instalar y conserva las DLL originales que reemplaces.

<details>
<summary><b>Sin la aplicación: instaladores por script e instalación manual</b></summary>

`Retoque-v<version>.zip` contiene los mismos archivos con instaladores por script. Extráelo en una carpeta aparte y
cierra el juego; después ejecuta `install-windows.cmd` (Windows) o `bash install-linux.sh` (Linux / Proton). Indícale
la carpeta que contiene el ejecutable del juego, mantén `dxgi.dll` salvo que el juego necesite otro nombre de proxy y
responde **yes** (sí) a **Turn Neural Rendering on?** (¿activar Neural Rendering?). Ambos se niegan a actuar con
juegos en ejecución, con archivos que no son de OptiScaler y con un segundo proxy, y ambos permiten una vista previa
con `--dry-run` / una simulación.

Las opciones, la copia manual y los detalles de Proton están en
[Instalación](https://github.com/gabrielmaialva33/retoque/wiki/Installation-es).

</details>

## Cómo funciona

Como OptiScaler, Retoque es una DLL que el juego carga con el nombre de una DLL del sistema. Reenvía todo a la DLL
real, salvo las llamadas que le interesan: las llamadas al escalador del juego y sus presentaciones (presents). Ahí es
donde se ejecuta la pasada.

```mermaid
flowchart LR
  game([Juego]) --> render["Renderizar la escena"]
  render --> up["DLSS / FSR / XeSS"]
  up --> nr1{{"NR tras el escalado"}}
  nr1 --> hud["Dibujar el HUD"]
  hud --> fg["Generación de fotogramas opcional<br/>DLSS-G o FSR-FG"]
  render --> finished["Terminar el fotograma y el HUD<br/>con o sin escalado"]
  finished --> nr2{{"NR en la presentación"}}
  nr2 --> fg
  fg --> screen([Pantalla])

  subgraph model["el modelo"]
    fwd["nvngx.dll_dlssnr.dll<br/>reenviador"] --> ngx[("NVIDIA NGX<br/>nvngx_dlssnr.dll")]
  end
  nr1 -.-> fwd
  nr2 -.-> fwd

  classDef pass fill:#F0A845,stroke:#E07F2C,color:#1A140A
  classDef step fill:#2B323D,stroke:#404959,color:#D6DBE2
  classDef edge fill:#121418,stroke:#F0A845,color:#F8C66C
  classDef data fill:#404959,stroke:#8E97A4,color:#fff
  class nr1,nr2 pass
  class render,up,hud,fg,finished,fwd step
  class game,screen edge
  class ngx data
```

- Son ubicaciones alternativas. Después del escalador (el valor por defecto en D3D12), la pasada ve una imagen lineal
  con la profundidad y el movimiento del juego, antes de que se dibuje el HUD; en la presentación, cubre los juegos
  sin escalador y ve la imagen terminada.
- Los juegos con DLSS, FSR 2/3 o XeSS pueden tomar la ruta del escalador, porque OptiScaler convierte sus llamadas en
  el mismo camino. Consulta el [README de OptiScaler](https://github.com/optiscaler/OptiScaler#readme) para el cambio
  de escalador, la generación de fotogramas y el spoofing.
- El modelo solo responde a llamadores cuya ruta contiene `nvngx.dll`; de ahí el pequeño reenviador (forwarder),
  compilado por este proyecto sin código de NVIDIA. D3D12 también ofrece `ModelLoader=direct`.

Las rutas por API, las etapas dentro de la pasada y los juegos medidos están en
[Cómo funciona](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-es) y
[Estado](https://github.com/gabrielmaialva33/retoque/wiki/Status-es).

## La aplicación de escritorio

<div align="center">
<img src="docs/images/retoque-app-game.png" width="88%" alt="La página de Cyberpunk 2077 en la aplicación Retoque: 'Retoque up to date' con las acciones Optimize…, Play y More; recuadros para la RTX 4090, Retoque (actualizado), Neural Rendering (activado, modelo 310.9.16.0), generación de fotogramas (DLSS-G, la del propio juego) y DLSS (SR, RR, FG); la pestaña Overview con la opción de lanzamiento de Steam para pegar.">
</div>

La página de un juego dice lo que tiene el juego (tarjeta gráfica, Retoque, Neural Rendering, generación de
fotogramas, sus archivos DLSS) encima de cinco pestañas. **Overview** (Resumen) incluye las instrucciones de
lanzamiento y ReShade. **Settings** (Configuración) explica las opciones seleccionadas y te permite deshacer el último
cambio. **Components** (Componentes) abarca los modelos NR, DLSS, sm86 y LSFG. **Before / after** (Antes / después)
compara pares de capturas; **Capture now** (Capturar ahora) escribe un archivo de solicitud temporal mientras el juego
está en ejecución. **Logs** (Registros) muestra las sesiones actual y anteriores. Las imágenes son de la aplicación real
en Linux, en inglés.

La aplicación de escritorio se compila desde este repositorio y se distribuye para Windows y Linux desde
`retoque-v0.3.0`. Para ejecutarla desde una copia del repositorio, usa `cd tools/app && cargo run -p retoque-app`.

La compilación de la aplicación, las reglas que respeta y lo que sus pruebas no demuestran están en
[`tools/app/README.md`](tools/app/README.md); un recorrido por cada pestaña está en
[La aplicación de escritorio](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app-es).

## Requisitos

- Una **GPU NVIDIA RTX**. `WorkingScale=auto` ejecuta el modelo a escala completa en RTX 40 y posteriores, y a media
  escala en RTX 20 y 30.
- **`nvngx_dlssnr.dll`**, el modelo de Neural Rendering. **310.9.16:** la compilación original de NVIDIA requiere
  Blackwell. Las RTX 20/30/40 necesitan una compilación compatible. El preset 2 selecciona los pesos de octubre
  (consulta las [notas sobre el modelo](docs/dlssnr/design/model-310-9-16.md)).
- En **Components → Your models** (Componentes → Tus modelos), importa tu archivo, elige **Use in this game…** (usar
  en este juego) y confirma el cambio de configuración. La aplicación guarda el archivo en su carpeta de datos y
  establece `[DlssNr] ModelFile` para el siguiente inicio. Con `ModelFile=auto`, puedes en cambio poner
  `nvngx_dlssnr.dll` junto al ejecutable del juego o al proxy. La comprobación de compatibilidad no demuestra que el
  juego haya cargado el modelo.
- Un juego de Windows de 64 bits en Windows, o en Linux con Proton, y un controlador de NVIDIA reciente. Hay pruebas en
  Linux documentadas con 615.78 y 620.73.04; no se ha establecido una versión mínima del controlador.
- La aplicación v0.3.5 para Linux requiere glibc 2.43 o posterior. En distribuciones más antiguas,
  [compila la aplicación desde el código fuente](tools/app/README.md#build-and-run).

## Documentación

Las guías están en la **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki/Home-es)**; las notas de diseño y las
evidencias permanecen en [`docs/`](docs/README.md).

| Quieres… | Página |
|:--|:--|
| Instalar por script o a mano, y configurar Proton | [Instalación](https://github.com/gabrielmaialva33/retoque/wiki/Installation-es) |
| Conocer el menú, las teclas rápidas y las claves de `[DlssNr]` | [Usar Retoque](https://github.com/gabrielmaialva33/retoque/wiki/Using-Retoque-es) |
| Ver qué ruta toma tu juego y qué hace la pasada | [Cómo funciona](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-es) |
| Comprobar qué se ha medido, por API y por juego | [Estado](https://github.com/gabrielmaialva33/retoque/wiki/Status-es) · [capacidades y evidencias](docs/capabilities.md) |
| Superar un problema conocido | [Problemas conocidos](https://github.com/gabrielmaialva33/retoque/wiki/Known-issues-es) |
| Recorrer la aplicación de escritorio | [La aplicación de escritorio](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app-es) |
| Compilarlo o ejecutar las pruebas | [Compilación y pruebas](https://github.com/gabrielmaialva33/retoque/wiki/Building-and-tests-es) |
| Consultar una opción | Opciones seleccionadas en [`Config.md`](Config.md); las claves incluidas y sus valores por defecto en el `OptiScaler.ini` comentado |

## Para mantenedores

```bash
./build-local.sh Release                           # MSVC under Wine on Linux (Windows: OptiScaler.sln, x64)
python3 tests/run_all.py --tier host --jobs 4      # decision logic and contracts against fakes, no GPU
python3 tools/check_docs.py                        # documentation links and the generated test catalogue
cd tools/app && cargo test --workspace             # the desktop app
```

> [!WARNING]
> No ejecutes `git submodule update --init --recursive` a ciegas: `external/FidelityFX-SDK` es muy grande y se deja
> parcial a propósito. Usa clang-format **22**.

El nivel host no dice nada sobre la calidad de imagen ni el rendimiento; el nivel Wine compila DLL reales y ejercita
D3D12 y Vulkan reales. Empieza por [`CLAUDE.md`](CLAUDE.md) para las reglas de trabajo,
[`docs/maintenance.md`](docs/maintenance.md) para las compilaciones y las fusiones con upstream, y
[`tests/README.md`](tests/README.md) para las suites de pruebas.

<details>
<summary><b>Estructura del repositorio</b></summary>

| Ruta | Qué es |
|:--|:--|
| `retoque/` | Todo lo que añade este fork: el módulo de Neural Rendering, la generación de fotogramas sintetizada, LSFG y las traducciones del menú, en las mismas rutas relativas que en `OptiScaler/` |
| `OptiScaler/` | El árbol propio de OptiScaler con nuestros cambios, en las rutas de upstream para que las fusiones sigan siendo sencillas |
| `tools/` | Compilación, despliegue, instaladores, scripts de publicación y la aplicación de escritorio (`tools/app/`) |
| `tests/` | Las suites de pruebas y su ejecutor; [`tests/CATALOG.md`](tests/CATALOG.md) se genera automáticamente |
| `docs/` | Notas de diseño por tema, registros de Linux / Proton, notas de versión e historial |
| `Config.md` | Todas las claves del INI |

</details>

## Créditos

Retoque se apoya en el trabajo de otras personas. Los textos completos de las licencias están en
[`Licenses/`](Licenses/).

<details>
<summary><b>Proyectos y personas cuyo trabajo está en Retoque</b></summary>

- **[OptiScaler](https://github.com/optiscaler/OptiScaler)**, creado por [cdozdil](https://github.com/cdozdil), y
  sus colaboradores. GPL-3.0.
- **[OptiScaler_DLSSNR de Dagherbou](https://github.com/Dagherbou/OptiScaler_DLSSNR)**, el fork de DLSS-NR del que
  partió este módulo.
- **[RenoDX](https://github.com/clshortfuse/renodx)** (clshortfuse): la composición del color. clshortfuse también
  hizo la compilación parcheada del modelo 310.8.2.0.
- **[NVIDIA RTX Remix](https://github.com/NVIDIAGameWorks/dxvk-remix)**: el paso de recuperación de altas luces.
- **[optimizer-fps-dlss5](https://github.com/BeliyG3/optimizer-fps-dlss5)** (BeliyG3, MIT): el mapeo de la compresión
  periférica y el arrastre de la cadencia del modelo.
- **[DLSS5-Feeder](https://github.com/jlrouzies-fr/DLSS5-Feeder)** (jlrouzies-fr, MIT): la compuerta del
  estabilizador de salida y las correcciones de las guías a escala reducida.
- **[dlss5-bridge](https://github.com/NIGos/dlss5-bridge)** (NIGos, MIT): la ruta de la función 18 del cargador de
  NGX.
- **[OptiScaler-DLSSNR-PreSR-Multipass](https://github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass)** (wilsjo2,
  GPL-3.0): el cargador directo del modelo, la ampliación con DLSS y la integración de la compresión periférica.
- **[OptiScaler-F5-DLSSNR-Multipass](https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass)** (janblade,
  GPL-3.0): "Measure detail", los ámbitos por hilo, las ideas de cadencia del modelo y de omisión del ViT, el bloqueo
  compartido del menú en D3D12, el recorte entre pasadas / `PassFeedback` y el traspaso con la misma edad temporal
  (PR #7, #18, #41, #55, #61), y la limpieza de los hooks de DLSS-G de un juego cuando OptiScaler crea la swapchain de
  FG (PR #347).
- **[OptiScaler_DLSSNR de kkyleeb21](https://github.com/kkyleeb21/OptiScaler_DLSSNR)** (kkyleeb21, GPL-3.0): las
  protecciones de pausa sin FG, el descubrimiento de la ruta de DLSS en Unreal Engine y la eliminación del jitter de
  los vectores de movimiento tras el escalado (`D18`, adaptado).
- **ShyVortex** (a través del OptiScaler de hhkbble): la corrección del reingreso en la presentación al hacer alt-tab.
  **[HelixSR-Scaler](https://github.com/lonewolf0622/HelixSR-Scaler)** (lonewolf0622, GPL-3.0): correcciones del
  ciclo de vida de los objetos de FG. **ShyVortex**, a partir del trabajo de **wilsjo2**: la protección de XeFG contra
  presentaciones ajenas y la comprobación de identidad COM.
- **[OptiScaler_DLSSNR de scottmudge](https://github.com/scottmudge/OptiScaler_DLSSNR)**: el hook de presentación y
  la reutilización de descriptores, reescritos aquí.
- **[Skynizz](https://github.com/Skynizz/optiscaler-dlss5)**, **hhkbble** y **sqmq13**: el enganche de la exposición,
  la transferencia residual y las correcciones de valores con signo, adaptados.
- **[KleberMotta](https://github.com/KleberMotta/OptiScaler-DLSS5-MFG-RTX40)**,
  [ImDreamt](https://github.com/ImDreamt/MFGAdaUnlock-RenoDx),
  [mavismmg](https://github.com/mavismmg/MFGAdaUnlock-RenoDx) y
  [dashdogy](https://github.com/dashdogy/RTX40MFG-Unlock): la regla del fragmento de DLSS-G.
- **[AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)** (partes MIT): el flujo óptico
  detrás de `SynthMotion`.
- **[dxvk-nvapi](https://github.com/jp7677/dxvk-nvapi)** (jp7677): las cabeceras de NVIDIA Optical Flow (MIT).
- **[lsfg-vk](https://github.com/PancakeTAS/lsfg-vk)** (PancakeTAS): la estructura de la pasada LSFG 3.1 que sigue el
  estudio de LSFG, a partir de `v1.0.0` (MIT) y `8b0da266` (GPL-3.0-or-later). La aplicación y los paquetes para
  juegos no incluyen shaders de Lossless Scaling: la aplicación puede preparar una copia local con licencia o, con
  confirmación, descargar un paquete LSFG separado sujeto a los términos de Lossless Scaling.
- **y4my4my4m**, **RizziU** y **jackra1n**: correcciones para Linux/Proton de sus pull requests a OptiScaler
  ([#1138](https://github.com/optiscaler/OptiScaler/pull/1138),
  [#1131](https://github.com/optiscaler/OptiScaler/pull/1131),
  [#1163](https://github.com/optiscaler/OptiScaler/pull/1163)).

</details>

## Licencia

GPL-3.0, heredada de OptiScaler: consulta [`LICENSE`](LICENSE). Las partes de terceros conservan sus propias
licencias, listadas en [`Licenses/`](Licenses/). `Licenses/RenoDX_ATTRIBUTION.txt` debe acompañar a cualquier
compilación que distribuyas.

DLSS, NVIDIA y RTX son marcas comerciales de NVIDIA Corporation. Retoque es un proyecto independiente, no afiliado a
NVIDIA ni respaldado o soportado por ella. Los demás nombres pertenecen a sus propietarios.


<div align="center">
<img src="docs/images/retoque-footer.svg" width="100%" alt="">
</div>
