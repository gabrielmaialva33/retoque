# Usar Retoque

En `OptiScaler.ini`, cambia las claves existentes en su sitio. No añadas una segunda copia de una clave: el
analizador se queda con la última.

```ini
[DlssNr]
Enabled=true
; Optional: F7 toggles NR. No key is bound by default.
ToggleKey=0x76
```

> [!TIP]
> * **`Home`** abre el menú con el ini de la versión (`[Menu] ShortcutKey=0x24`); un ini conservado mantiene
>   su tecla, y la alternativa del repositorio es **Insert**. Su pestaña de Neural Rendering tiene las opciones
>   de abajo, las vistas de comparación y la fila de tiempos de GPU.
> * Con `[Log] LogToFile=true`, el `OptiScaler.log` junto al juego dice qué ruta tomó la pasada y
>   por qué. Cuando el modelo emite mensajes, aparecen como líneas `DLSS-NR model:`.
> * Otros valores por defecto del menú: **Page Up** muestra u oculta el overlay de FPS, **Page Down** cambia su
>   disposición y **End** activa y desactiva la generación de fotogramas, no NR.

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-simple.png" alt="El panel de Neural Rendering del menú del juego en su vista simple: Enable Neural Rendering marcado, la línea de estado 'Running.', un preset Look, un deslizador Detail strength y un grupo Compare con Apply the model, Hold frame, un Compare mode y 'Capture original and processed'." width="48%">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-advisor.png" alt="El mismo panel con todas las opciones visibles y el asesor de coste de NR terminado: unos FPS base objetivo, una tabla de opciones de escala y cadencia con los tiempos de GPU mediano, medio y más lento y la parte del fotograma que ocupa NR, la opción medida y un botón 'Apply measured choice'." width="36%">
</div>

El panel de Neural Rendering del menú: la vista simple a la izquierda y, a la derecha, el asesor de coste
experimental (D3D12). Prueba combinaciones de escala y cadencia en un orden de preferencia fijo y sugiere la primera
que cumple sus objetivos de tiempo del fotograma base, si la hay: no la de menor tiempo de GPU. Tú decides si
aplicarla; solo se ha probado con fixtures del host. Ambas imágenes son el panel de producción dibujado por
[`tools/menu-preview`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/menu-preview/README.md)
con valores inventados y sin juego, como indica su cabecera.

La tabla cubre una selección de claves de `[DlssNr]` y sus valores `auto` antes de que se apliquen los perfiles de
juego. Las opciones seleccionadas se explican en
[`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md); el `OptiScaler.ini`
comentado lista las claves incluidas y sus valores por defecto.

| Clave | `auto` significa | Qué hace |
|---|---|---|
| `Enabled` | false | Activa el módulo. |
| `ToggleKey` | ninguna tecla | Tecla rápida que activa y desactiva la pasada. |
| `HookMethod` | 1 (D3D12) | Dónde se ejecuta la pasada: 0 elige la ruta, 1 después del escalador, 2 en la presentación. Vulkan nativo usa `VulkanPresentHost` para la presentación en su lugar. |
| `TransferStrength` | 1.0 | Cuánto se acerca el fotograma a la imagen del modelo; 0 devuelve exactamente el fotograma del juego. |
| `WorkingScale` | 1.0 en RTX 40+, 0.5 en RTX 20/30 | La fracción del fotograma con la que trabaja el modelo. |
| `WhitePointSource` | 1 | De dónde viene el punto blanco: 0 blanco de papel, 1 la exposición del juego, 2 un análisis de la exposición. |
| `ModelLoader` | forwarder | `forwarder`, o `direct` (OptiScaler llama al modelo directamente). |
| `HighlightRecovery` | false | Mantiene las altas luces más cerca del fotograma del juego (de RTX Remix). |
| `Cadence` | 1 | Solo D3D12: ejecuta el modelo en un fotograma de cada N y arrastra su resultado entre medias (1 es cada fotograma). Necesita la profundidad y el movimiento del juego y normalmente se pausa durante la generación de fotogramas. |
| `StabilizerStrength` | 0 | Solo D3D12: mantiene estables los píxeles quietos (0 lo desactiva). |
| `GpuTiming` | false | Solo D3D12: tiempos de GPU de la pasada confirmados por fence. |
| `Compare` | 0 | 1 lado a lado, 2 cortinilla (0 lo desactiva). |
