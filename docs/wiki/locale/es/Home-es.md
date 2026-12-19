<div align="center">
<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-header.svg" width="100%" alt="Retoque: DLSS 5 Neural Rendering para juegos de PC.">
</div>

[English](Home) · [Português (Brasil)](Home-pt-BR) · **Español** · [简体中文](Home-zh-CN)

**Retoque** ejecuta el modelo DLSS 5 Neural Rendering de NVIDIA sobre la imagen de un juego, en juegos que nunca lo
incluyeron, en Linux (Proton) y Windows. Es un fork de [OptiScaler](https://github.com/optiscaler/OptiScaler): una DLL
proxy entre el juego y la API gráfica, sin parchear el juego. El [README](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/README.es.md)
es la versión corta; estas páginas son las guías.

> [!IMPORTANT]
> **La aplicación y los paquetes para juegos no incluyen `nvngx_dlssnr.dll`.** Importa tu propio modelo o confirma
> una descarga comunitaria separada cuando la aplicación de escritorio la ofrezca. Retoque usa una función de NGX no
> documentada y NVIDIA no le da soporte. No lo uses con juegos en línea.

| Página | Qué responde |
|:--|:--|
| [Instalación](Installation-es) | Requisitos, la aplicación, los instaladores por script, una instalación manual, Proton, el modelo |
| [Usar Retoque](Using-Retoque-es) | El menú del juego, las teclas rápidas y las claves de `[DlssNr]` |
| [Cómo funciona](How-it-works-es) | Dónde se ejecuta la pasada, qué ruta toma un juego, qué ocurre dentro de la pasada |
| [Estado](Status-es) | Qué está cubierto por API, y los juegos en los que se midió |
| [Problemas conocidos](Known-issues-es) | Problemas con una causa conocida, y qué hacer |
| [La aplicación de escritorio](The-desktop-app-es) | Un recorrido por la biblioteca de la aplicación y la página de un juego |
| [Compilación y pruebas](Building-and-tests-es) | Compilar la DLL, los niveles de pruebas y la estructura del repositorio |

Las notas de diseño, los registros de evidencias y las notas de versión permanecen en
[`docs/`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md) del repositorio; las
opciones seleccionadas se explican en
[`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md).
