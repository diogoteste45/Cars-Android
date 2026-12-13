# Carregamento e CPU na versão 0.81

## Projetos consultados

- [pcrecomp](https://github.com/sp00nznet/pcrecomp) e [NFSU2 Android Evolved](https://github.com/codepdbh/nfsu2-recompiled) usam tradução estática de x86 para C. O segundo documenta busca de símbolos por hash e escalonamento. Neste motor, os imports já são resolvidos na partida. O custo recorrente investigado foi a busca das instruções interpretadas.
- [NFSU2 Revived](https://github.com/mininxd/NFSU2-Revived-Android) separa o trabalho de compatibilidade Android da implementação de referência. Mantivemos a interface do motor e isolamos a leitura antecipada no Android.
- [FEX](https://github.com/FEX-Emu/FEX/blob/main/FEXCore/Source/Interface/Core/LookupCache.h) usa níveis de cache para localizar código. Aqui a primeira consulta aponta para uma instrução decodificada. Não há compilação dinâmica. A entrada só vale na sessão atual, em memória permanente e com bytes idênticos. A troca de instrução invalida a referência anterior.
- [x86-recomp-lifter](https://github.com/Plastiquewind/x86-recomp-lifter) trata operações x87 com análise de pilha. Aqui a pilha continua dinâmica. O interpretador seleciona a operação diretamente pelo identificador do decodificador e mantém SoftFloat.
- [DXVK](https://github.com/doitsujin/dxvk#graphics-pipeline-library) documenta o cache de shaders. O Android já configura caminhos separados por driver e backend. Não alteramos os shaders, a resolução ou o limite térmico.

As implementações são próprias. Nenhuma biblioteca nova foi incorporada.

## Como comparar

Use o mesmo aparelho, perfil gráfico, limite de quadros, sequência de entrada e estado do coletor. Separe a primeira execução das seguintes. Compare o tempo até o menu interativo e até o primeiro controle da corrida. Use a mediana de três execuções por versão. Compare janelas equivalentes de PERF e confira a condição térmica. Present inclui esperas do escalonador e não mede diretamente o tempo da GPU.

Em CPU, divida a variação de l1_hits pela variação de interpreted. Os acertos de L1 já estão incluídos em decode_hits. Operações REP podem processar vários bytes por execução. Um contador menor não prova ganho de tempo. Em LOAD, bytes_read conta o que o jogo recebeu, independentemente das sugestões de leitura ao kernel.
