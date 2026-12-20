# Instalación

## Requisitos

- Una **GPU NVIDIA RTX**. El coste depende mucho de la arquitectura: `WorkingScale=auto` ejecuta el modelo
  a escala completa en RTX 40 y posteriores, y a media escala en RTX 20 y 30.
- **`nvngx_dlssnr.dll`**, el modelo de Neural Rendering. La aplicación y los paquetes para juegos no lo incluyen:
  importa el tuyo o confirma una descarga comunitaria separada cuando la aplicación de escritorio la ofrezca. El
  **310.9.16** original de NVIDIA requiere Blackwell; las RTX 20/30/40 necesitan una compilación compatible, y el
  **Preset 2** selecciona los pesos de octubre (consulta las
  [notas sobre el modelo](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/model-310-9-16.md)). El antiguo 310.8.2.0 es un parche comunitario de
  310.8.0.0, que falla.
- En la aplicación, **Components → Your models** (Componentes → Tus modelos): importa el archivo, elige **Use in this
  game…** (usar en este juego) y confirma el cambio de configuración. La aplicación guarda el archivo en su carpeta de
  datos y establece `[DlssNr] ModelFile` para el siguiente inicio. Con `ModelFile=auto` puedes en cambio poner
  `nvngx_dlssnr.dll` junto al ejecutable del juego o al proxy. La comprobación de compatibilidad no demuestra que el
  juego haya cargado el modelo.
- **`nvngx.dll_dlssnr.dll`**, el reenviador (forwarder), compilado por este proyecto.
- Un juego de Windows de 64 bits, en Windows o en Linux con Proton, y un controlador de NVIDIA reciente. Hay pruebas
  en Linux documentadas con 615.78 y 620.73.04; no se ha establecido una versión mínima del controlador.
- La aplicación precompilada para Linux requiere glibc 2.43 o posterior. En distribuciones más antiguas,
  [compila la aplicación desde el código fuente](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md#build-and-run).

Haz una copia de seguridad de la carpeta del juego antes de instalar y conserva las DLL originales que reemplaces.

## Con la aplicación de escritorio

Descarga la aplicación desde la [última versión](https://github.com/gabrielmaialva33/retoque/releases/latest): `Retoque-Setup-<version>.exe` en Windows (se instala para tu usuario, sin derechos de administrador; SmartScreen puede pedir **More info → Run anyway** (Más información → Ejecutar de todas formas) porque el instalador no está firmado), o `retoque-app-<version>-linux-x64.tar.gz` en Linux (extráelo y ejecuta `retoque-app`). 

1. Cierra el juego. El instalador de Windows incluye los archivos de Retoque para el juego. En Linux, si faltan los
   archivos, haz clic en **Retoque files** (archivos de Retoque) en la parte inferior de la ventana, elige
   **Download release…** (descargar versión) y confirma, o selecciona una carpeta local.
2. Selecciona el juego y haz clic en **Install and optimize…** (instalar y optimizar). Si se ofrece, revisa por
   separado la descarga opcional del modelo comunitario. Comprueba que Neural Rendering está activado en el plan de
   instalación y luego confirma.
3. Si todavía necesitas un modelo, consulta [Requisitos](#requisitos). En Proton, sigue las instrucciones de
   lanzamiento de **Overview** (Resumen). Inicia el juego y pulsa **Home** con el INI de la versión, o tu tecla de menú
   actual si conservaste tu INI.

La aplicación y los instaladores por script registran los cambios en `.retoque/receipt.txt` y guardan copias de
seguridad en `.retoque/backup/`; la desinstalación conserva las ediciones posteriores. Consulta
[La aplicación de escritorio](The-desktop-app-es).

## RT y reconstrucción de rayos con sm86

Para RTX 20/30 con DLSS-G o reconstrucción de rayos:

1. Instala **dlssg_for_sm86 0.4.3-bugfix2** con su propio `version.dll` o `winmm.dll`, y Retoque en `dxgi.dll`.
   La aplicación no permite elegir el mismo proxy para ambos.
2. Establece `[DlssNr] ApplyAfterRR=true` para ejecutar NR sobre la imagen sin ruido de RR; sin esa opción, NR la deja
   intacta. El passthrough nativo de RR permite RT/RR con sm86, y NR sigue mientras sm86 genera fotogramas a 2x–4x.
3. Para restaurar la ruta anterior con el wrapper, establece `[DLSSD] Sm86Passthrough=false`.

Evidencia de campo, no una promesa general de compatibilidad: **RTX 3060, controlador 621.14, Mortal Shell II,
2026-12-20**. Sin fallos del controlador; NR se ejecutó en **1 de 4 presentaciones con FG 4x**. Otros juegos y GPU
siguen necesitando su propia validación.

## Con los instaladores por script

<details open>
<summary><b>Linux (Proton)</b></summary>

1. Extrae el zip de la versión en una carpeta aparte, cierra el juego y ejecuta allí `bash install-linux.sh`.
2. Introduce la carpeta del ejecutable del juego y el nombre del proxy. Acepta la pregunta sobre NR para establecer
   `[DlssNr] Enabled=true`. Las claves existentes se reemplazan en su sitio; un ini de usuario conservado se respalda
   para la desinstalación.
3. Aporta tu propio `nvngx_dlssnr.dll` junto al juego. El instalador copia el `_nvngx.dll` de Wine del controlador
   desde las ubicaciones estándar de NVIDIA; `--no-nvngx` lo desactiva. Si falta, el instalador te lo indica.
   Vuelve a ejecutar el instalador después de actualizar el controlador para renovar una copia que instaló antes.
4. Para `dxgi.dll`, usa las opciones de lanzamiento de Steam `WINEDLLOVERRIDES="dxgi=n,b" %command%`.

Instalación por línea de comandos: `bash install-linux.sh --enable-nr "/path/to/game/bin64" dxgi.dll`.
Previsualiza con `--dry-run`; deshaz con `bash install-linux.sh --uninstall "/path/to/game/bin64"`.
El instalador se niega a actuar con juegos en ejecución, con archivos desconocidos en conflicto y con un segundo
proxy de OptiScaler. Usa `--keep-reshade` para conservar ReShade, o `--replace-foreign` solo después de revisar el
conflicto indicado. Los archivos reemplazados se registran en `.retoque/backup/`; la desinstalación los restaura y
no toca las ediciones posteriores del usuario.

</details>

<details>
<summary><b>Windows</b></summary>

Desde un zip de la versión:

1. Extrae el zip en cualquier lugar, cierra el juego y haz doble clic en `install-windows.cmd`. Indícale la carpeta
   que contiene el ejecutable del juego (arrástrala a la ventana) y elige Install, Uninstall o una simulación
   (dry run).
   - Instala `OptiScaler.dll` como `dxgi.dll` (o el nombre que indiques), el reenviador y la carpeta `OptiScaler\`,
     y `OptiScaler.ini` solo si el juego no tiene uno.
   - Se niega a actuar mientras el juego está en ejecución, cuando un archivo que estorba no es de OptiScaler
     (ReShade, otro mod) y cuando otro nombre de proxy en esa carpeta ya contiene OptiScaler. El mensaje indica la
     opción de línea de comandos que anula cada caso (`-KeepReShade`, `-ReplaceForeign`, `-AllowSecondProxy`).
   - Todo lo que reemplaza va a `.retoque\backup\` en la carpeta del juego, y Uninstall lo devuelve a su sitio.
   - Nunca incluye, copia ni elimina `nvngx_dlssnr.dll`; pon el tuyo junto al ejecutable del juego.
2. Responde **yes** (sí) a **Turn Neural Rendering on?** (¿activar Neural Rendering?), o pasa `-EnableNR` en la
   línea de comandos. La línea `[DlssNr] Enabled` existente se reemplaza en su sitio; la desinstalación restaura un
   ini conservado que el instalador editó.

A mano, en su lugar:

1. Copia `OptiScaler.dll`, `OptiScaler.ini`, `nvngx.dll_dlssnr.dll` y tu `nvngx_dlssnr.dll` junto al
   ejecutable del juego.
2. Cambia el nombre de `OptiScaler.dll` a un nombre de proxy, como `dxgi.dll` o `winmm.dll`. Para usar
   `setup_windows.bat` en su lugar, cópialo antes desde el ZIP de scripts a la misma carpeta.
3. Activa el módulo en `OptiScaler.ini` (consulta [Usar Retoque](Using-Retoque-es)). Una instalación manual no tiene
   recibo: restaura tus propias copias de seguridad para deshacerla.

</details>

> [!CAUTION]
> Mantén **un solo proxy de OptiScaler** por carpeta de juego. Si hay sm86, debe usar un nombre de proxy distinto; consulta [Problemas conocidos](Known-issues-es).

**Home** abre el menú con el ini de la versión. Un ini conservado mantiene tu tecla de menú actual (la alternativa del
repositorio es Insert). **F7 solo activa y desactiva NR si estableces `[DlssNr] ToggleKey=0x76`**; por defecto no hay
ninguna tecla asignada.
