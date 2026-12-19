# Cómo funciona

Como OptiScaler, Retoque es una DLL que el juego carga con el nombre de una DLL del sistema. Reenvía
todo a la DLL real del sistema, salvo las llamadas que le interesan: las llamadas al escalador del juego y
sus presentaciones (presents). Ahí es donde se ejecuta la pasada de Neural Rendering.

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-routes.svg" alt="Entradas: DLSS, FSR 2/3 o XeSS; Direct3D 11; ningún escalador. Salidas: la pasada de Neural Rendering después del escalador en D3D12 y Vulkan, en el puente de D3D11 a D3D12, en el momento de la presentación y antes de la generación de fotogramas. El camino por defecto termina en el modelo, a través del reenviador y de NVIDIA NGX." width="760" />
</div>

> [!NOTE]
> **¿Por qué un reenviador (forwarder)?** El modelo solo responde a llamadores cuya ruta de módulo contiene
> `nvngx.dll`, así que sus llamadas pasan por `nvngx.dll_dlssnr.dll`, una pequeña DLL compilada por este proyecto.
> No contiene código de NVIDIA. En D3D12, `[DlssNr] ModelLoader=direct` hace las mismas llamadas desde
> `OptiScaler.dll`.

## Dónde se ejecuta la pasada

Retoque ejecuta la pasada en una de dos ubicaciones alternativas: justo después del escalador, mientras la imagen
sigue siendo lineal y el HUD aún no se ha dibujado, o en el momento de la presentación, sobre la imagen terminada y
antes de la generación de fotogramas opcional.

```mermaid
flowchart LR
    game([Juego]) --> render["Renderizar la escena"]
    render --> up["DLSS / FSR / XeSS"]
    up --> nr1{{"NR tras el escalado<br/>HookMethod=1"}}
    nr1 --> hud["Dibujar el HUD"]
    hud --> fg["Generación de fotogramas opcional"]
    render --> finished["Terminar el fotograma y el HUD<br/>con o sin escalado"]
    finished --> nr2{{"NR en la presentación<br/>HookMethod=2"}}
    nr2 --> fg
    fg --> screen([Pantalla])

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class nr1,nr2 nr
```

Son ubicaciones alternativas. En D3D12, `HookMethod=auto` equivale por defecto a `1` (tras el escalado), que deja el
HUD intacto; `0` selecciona la ruta automáticamente y `2` solicita la presentación, que cubre los juegos sin
escalador y ve la imagen terminada, HUD incluido. Vulkan nativo usa `VulkanPresentHost` para la presentación en su
lugar. Un `Stage=1` experimental puede ejecutar NR antes del escalado. El cargador por defecto usa el reenviador
incluido; D3D12 también ofrece `ModelLoader=direct`.

La imagen de arriba responde a **qué ruta toma tu juego**; el menú y `OptiScaler.log` dicen cuál tomó.

> [!TIP]
> Un juego D3D11 sin escalador ejecuta la pasada en la propia swapchain del puente con `HookMethod=2`; eso se
> decide cuando se crea la swapchain, así que cambiarlo requiere reiniciar. Un juego D3D11 que tiene un
> escalador recibe la pasada cuando OptiScaler ejecuta ese escalador a través del puente (uno de los escaladores
> "w/Dx12" de su menú).

## Dentro de la pasada

El modelo nunca ve directamente el fotograma del juego. Retoque le prepara una entrada, lo ejecuta y compone
la respuesta de vuelta en la propia imagen del juego, conservando los colores y las altas luces del juego.

```mermaid
flowchart LR
    frame["Fotograma del juego<br/>+ profundidad, vectores de movimiento,<br/>exposición"] --> prep["Preparar la entrada<br/>punto blanco, escala de trabajo,<br/>compresión periférica"]
    prep --> model["Modelo DLSS 5 NR<br/>función 18 de NGX"]
    model --> comp["Componer<br/>proporción de luminancia + tono OkLab<br/>(diseño de RenoDX)"]
    frame -.->|"el fotograma del juego, conservado"| comp
    comp --> mix["Intensidad de transferencia<br/>0 = el fotograma del juego, bit a bit"]
    mix --> out["De vuelta en el fotograma"]

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class model nr
```

Etapas opcionales, todas desactivadas o neutras por defecto:

- **Cadencia del modelo** ejecuta el modelo en un fotograma de cada N y arrastra su resultado a lo largo de los
  vectores de movimiento entre medias. Una opción para ganar FPS; cuesta algo de estabilidad en movimiento.
- **Estabilizador de salida** mantiene estables los píxeles quietos, controlado por la entrada del modelo, de modo que
  los píxeles en movimiento siempre muestran la respuesta actual.
- **Recuperación de altas luces** (de RTX Remix) mantiene las altas luces más cerca del fotograma del juego.
