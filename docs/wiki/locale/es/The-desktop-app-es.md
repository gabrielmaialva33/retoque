# La aplicación de escritorio

Un instalador y gestor único, en una ventana, para Linux y Windows. Encuentra tus juegos (Steam, Heroic, Lutris, Epic,
GOG y las carpetas que añadas), instala, actualiza y elimina Retoque en cada uno, cambia la configuración de un juego,
elige su modelo NR y lee sus registros. Revisa los cambios en el juego antes de aplicarlos: la aplicación bloquea las
instalaciones, desinstalaciones y cambios de configuración mientras el juego está en ejecución. Se compila desde este
repositorio y se distribuye para Windows y Linux desde `retoque-v0.3.0`; para ejecutarla desde una copia del
repositorio, usa `cd tools/app && cargo run -p retoque-app`.

Las imágenes son de la aplicación real (`retoque-app` 0.3.5) en Linux, en inglés, con los juegos del equipo del
mantenedor.

## La biblioteca

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-library.png" width="100%" alt="La biblioteca: una cuadrícula de portadas de juegos bajo 'With Retoque 12', con un cuadro de búsqueda y los controles 'Needs attention', 'Installed only', 'Add folder…' y 'Your folders'.">

La cabecera indica la tarjeta gráfica que encontró la aplicación. **Needs attention** (requiere atención) muestra
actualizaciones, instalaciones incompletas o no registradas, y juegos con advertencias o errores en la comprobación de
estado; **Add folder…** (añadir carpeta) acepta un juego que los launchers no conocen.

## La página de un juego

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-game.png" width="100%" alt="La página de Cyberpunk 2077: las acciones Optimize…, Play y More; recuadros para la tarjeta gráfica, Retoque, Neural Rendering, la generación de fotogramas y DLSS; la pestaña Overview con la opción de lanzamiento de Steam para pegar.">

Los recuadros dicen lo que tiene el juego: la tarjeta gráfica, Retoque (actualizado o no), Neural Rendering y su
modelo, la generación de fotogramas y los archivos DLSS del juego. **Optimize…** (optimizar) revisa en un solo plan la
configuración que necesitan esta tarjeta y este juego. En Proton, la pestaña Overview muestra las instrucciones de
lanzamiento; también contiene ReShade.

**Overview** (Resumen) incluye las instrucciones de lanzamiento y ReShade. **Settings** (Configuración) explica las
opciones seleccionadas y te permite deshacer el último cambio. **Components** (Componentes) abarca los modelos NR,
DLSS, sm86 y LSFG. **Before / after** (Antes / después) compara pares de capturas; **Capture now** (Capturar ahora)
escribe un archivo de solicitud temporal mientras el juego está en ejecución. **Logs** (Registros) muestra las
sesiones actual y anteriores.

## Configuración

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-settings.png" width="100%" alt="La pestaña Settings: un cuadro de filtro, 'Only changed', 'Undo last change…' y la sección Neural Rendering con Automatic / On / Off y la etapa de NR.">

Opciones seleccionadas, agrupadas, con lo que significa **Automatic** (automático) para cada una. Los cambios se
guardan para el siguiente inicio y se bloquean mientras el juego está en ejecución; **Undo last change…** (deshacer el
último cambio) retrocede un paso.

## Componentes

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-components.png" width="100%" alt="La pestaña Components: el modelo NR que usa este juego, 310.9.16.0, de tus modelos, marcado como compatible con la tarjeta gráfica.">

El modelo NR del juego, los archivos DLSS del juego, sm86 y LSFG. En **Your models** (tus modelos), importa un
archivo, elige **Use in this game…** (usar en este juego) y confirma: la aplicación guarda el archivo en su carpeta de
datos y establece `[DlssNr] ModelFile` para el siguiente inicio. La comprobación de compatibilidad no demuestra que el
juego haya cargado el modelo. Los paquetes no incluyen shaders de Lossless Scaling: la aplicación puede preparar una
copia local con licencia o, con confirmación, descargar un paquete LSFG separado sujeto a los términos de Lossless
Scaling.

La compilación, las reglas que respeta la aplicación y lo que sus pruebas no demuestran están en
[`tools/app/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md).
