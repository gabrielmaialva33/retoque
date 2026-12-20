# Problemas conocidos

> [!CAUTION]
> Mantén **un solo proxy de OptiScaler** por carpeta de juego. Dos copias de Retoque cargadas a la vez solían pelearse
> por los mismos hooks hasta que el juego se cerraba al iniciar; ahora la segunda solo reenvía sus exportaciones, y la
> primera registra `Another OptiScaler loaded in this process and only forwards its exports` con su ruta. La línea del
> log `CheckWorkingMode OptiScaler working as <name>` dice cuál se está ejecutando.
>
> sm86 es otro cargador, no una segunda copia de Retoque: dale `version.dll` o `winmm.dll` y Retoque `dxgi.dll`.
> Para RT/RR usa **0.4.3-bugfix2** y `[DlssNr] ApplyAfterRR=true`; NR puede continuar con FG 2x–4x de sm86.
> `[DLSSD] Sm86Passthrough=false` restaura la ruta anterior. Consulta la [configuración de sm86](Installation-es#rt-y-reconstrucción-de-rayos-con-sm86).

- **Juegos D3D bajo Proton:** si el overlay de Vulkan entra en conflicto con DLSS-G de Streamline bajo vkd3d-proton o
  DXVK, prueba `[Vulkan] SkipHooks=true` para usar el overlay de D3D. No lo establezcas en juegos Vulkan nativos: no
  tienen el overlay de D3D como alternativa.
- **Un prefijo sin `nvapi64.dll`** (Divinity es uno) hace que NGX rechace el modelo con `FAIL_PlatformError`.
  Con NR y los perfiles de juego activados, Retoque busca el `nvapi64.dll` de Proton cuando el prefijo no lo tiene. Si
  la detección falla, establece `[Libraries] NvapiPath` en el `files/lib/wine/nvapi/x86_64-windows/nvapi64.dll` de
  Proton.
- **La pasada en la presentación no tiene profundidad ni movimiento del juego** en juegos sin escalador, así que el
  modelo puede dejar estelas (ghosting) cuando la cámara se mueve. `[DlssNr] ZeroGuideReset=true` elimina las estelas
  a costa del suavizado temporal; el puente D3D11 usa las guías del DLSS nativo cuando el juego las tiene.
- **Las swapchains HDR10 y scRGB** se muestran sin tocar en el momento de la presentación salvo que actives el
  experimental `[DlssNr] HdrPresent` (D3D12 y el puente D3D11); los demás formatos HDR nunca se tocan.
- **El present host de Vulkan** (`VulkanPresentHost`, para juegos Vulkan sin escalador y juegos D3D bajo
  DXVK/vkd3d-proton) es un experimento: desactivado por defecto, y se retira mientras se ejecuta la generación de
  fotogramas.
- **DOOM Eternal con el controlador de NVIDIA para Linux 620.73.04** se detiene con un fallo de GPU (Xid 13, a veces
  Xid 109) tras aproximadamente un minuto (RTX 4090, 2026-11-20). El fallo también se observó sin Retoque; funcionó con
  615.78.
- **Windows** se prueba en una sola RTX 3060. Los informes desde Windows nativo son especialmente útiles porque Proton
  puede aceptar llamadas que Windows rechaza.
