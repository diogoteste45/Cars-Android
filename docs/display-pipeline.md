# Apresentação opcional no Android

O caminho padrão conecta o DXVK diretamente à superfície Android. Com FSR 1 ou interpolação, o Vulkan produz uma SurfaceTexture na resolução do jogo. Uma thread com contexto GLES 3.1 consome a imagem externa e apresenta o resultado. Os comandos de toque e o medidor ficam em uma camada separada.

## Preparação dos shaders

Use o repositório [FidelityFX-FSR](https://github.com/GPUOpen-Effects/FidelityFX-FSR/tree/a21ffb8f6c13233ba336352bdff293894c706575) da AMD na revisão indicada. O script inclui a licença MIT da AMD no diretório de saída e adapta literais inteiros para GLSL ES. O diretório de assets gráficos fica fora do Git.

```sh
python3 tools/build-fsr1.py "$FSR_ROOT" "$ANDROID_NDK_HOME/shader-tools/linux-x86_64/glslc" "$GRAPHICS_ASSETS"
```

Inclua a pasta display gerada nos assets Android. O launcher esconde as opções se faltarem shaders. A ampliação de 480p ou 540p para 720p executa EASU e depois RCAS, com nitidez de 0,6 stops. Em 720p a ampliação fica inativa.

## Interpolação experimental

O estimador próprio procura deslocamentos em blocos usando duas imagens reais. A interpolação usa amostras deslocadas em sentidos opostos e dá preferência à imagem atual quando há pouca confiança. Pode produzir artefatos em cortes, oclusões e texto do jogo. A apresentação intermediária acrescenta latência. A geração depende de duas medidas estáveis, pelo menos 24 FPS, margem de atualização da tela e estado térmico normal. O contador do jogo continua usando o DXVK. O ZIP de sessão distingue imagens originais e intermediárias enviadas ao compositor.

O efeito não implementa FSR 3.1. Este caminho só recebe a imagem final. A integração temporal requer dados adicionais do renderizador, inclusive profundidade e vetores de movimento.

## Comparação no aparelho

Repita a mesma corrida com as mesmas configurações. Primeiro mantenha os efeitos desligados, depois habilite um por vez. Compare o tempo por quadro e os contadores de CPU e de vértices, mantendo o mesmo ajuste de Aliviar CPU. A interpolação não acelera a simulação.
