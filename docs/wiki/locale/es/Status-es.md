# Estado

Qué cubre Retoque, según la API con la que renderiza el juego. "Medido" significa que se ejecutó en los juegos que
aparecen más abajo; todo lo demás dice lo que es.
[Capacidades y evidencias](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/capabilities.md)
tiene el registro que respalda cada línea.

| El juego renderiza con | Tiene un escalador (entradas DLSS, FSR o XeSS) | Dónde se ejecuta la pasada | Estado |
|---|---|---|---|
| Direct3D 12 | sí | sobre la salida del escalador (`HookMethod=1`, el valor por defecto) | Medido, con ray reconstruction y DLSS-G |
| Direct3D 12 | no | en la presentación (`HookMethod=2`) | Medido; ahí no hay profundidad ni movimiento del juego |
| Direct3D 11 | sí | a través del puente de D3D11 a D3D12 (un escalador "w/Dx12") | Medido |
| Direct3D 11 | sí, manteniendo el DLSS nativo | sobre la salida del DLSS nativo (`Dx11SceneStage`) | Experimental, desactivado por defecto |
| Direct3D 11 | no | en la propia swapchain del puente (`HookMethod=2`) | Medido en Divinity y The Witcher 3 (DX11) |
| Direct3D 11 | guías del DLSS nativo | puente en la presentación (`HookMethod=2`) | Medido en Sons Of The Forest |
| Vulkan | sí | sobre la salida del escalador | Medido |
| Vulkan | no | en la presentación (`VulkanPresentHost`) | Experimental, desactivado por defecto |
| Direct3D 9, Direct3D 10, OpenGL | | sin ruta propia; bajo Proton, DXVK convierte Direct3D 9 a 11 en Vulkan, que es para lo que está pensado el present host experimental de Vulkan | No cubierto en Windows; no medido bajo Proton |
| Cualquier API, juego de 32 bits | | | No cubierto: la aplicación se niega a instalarse en un juego de 32 bits |
| Cualquier ventana, sin hook en el juego | | un programa de captura aparte (solo Windows) | Experimental; compilado, aún no ejecutado en Windows |

Dos cosas dependen de la ruta. Las pasadas secuenciales (`Passes`, hasta 10) se ejecutan en Direct3D 12; Vulkan
nativo ejecuta una. El asesor de coste del menú cubre las rutas de Direct3D 12 y el puente D3D11, no Vulkan nativo.

Ejemplos por juego y ruta (Linux, Proton, RTX 4090). Son observaciones en compilaciones anteriores, no garantías de
compatibilidad para la última versión. Consulta las
[pruebas fechadas en juegos](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/games.md)
para los detalles de compilación, plataforma y GPU.

| Juego | Ruta |
|---|---|
| Crimson Desert | después del escalador (D3D12), con DLSS-G |
| Cyberpunk 2077 | después del escalador (D3D12), con ray reconstruction y DLSS-G |
| Divinity: Original Sin 2 | puente D3D11 en la presentación (sin escalador), con generación de fotogramas sintetizada |
| The Witcher 3 (DirectX 11) | puente D3D11 en la presentación (sin escalador) |
| Sons Of The Forest | puente D3D11 en la presentación, con las guías del DLSS nativo del juego |
| DOOM Eternal | Vulkan, más el overlay del menú |
| Hellraiser: Revival | perfil de presentación en D3D12 (`HookMethod=2`, `ZeroGuideReset=true`); cobertura del vídeo sin confirmar |
| PCSX2 | pasada de presentación en D3D12 |

Los [perfiles de juego](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/game-profiles.md)
integrados establecen valores de inicio por defecto para juegos seleccionados cuando NR está activado, registrados
como `DLSS-NR game profile:`. Las opciones explícitas tienen prioridad. Las compilaciones también se ejecutan en
Windows nativo con una RTX 3060.

> [!NOTE]
> Proton no es un validador de D3D12: acepta algunas llamadas que Windows rechaza. Los informes desde Windows son
> especialmente bienvenidos.
