# Recuperação v0.60 — auditoria do commit 9ab9d3b

Não se trata de uma recuperação integral do APK anterior. Nenhum dado do jogo foi utilizado. Inspeção estática dos arquivos da branch cars-marco-1-crt:

| Recurso | Estado anterior ao patch | Evidência / pendência |
|---|---|---|
| Fallback universal .text com bytes iguais ao PE e missing-blocks.tsv | Ausente | runtime/guest/run_pe.cpp declara que código ausente gera trap no AOT-only; trace_missing grava CARS_MISSING_EDGES, não o TSV solicitado. Não usar Unicorn nem tocar em proteção. |
| Handler de sinal + native-crash.txt | Parcial | GuestSignalProbe em run_pe.cpp; falta arquivo dedicado e confirmação de captura em threads Android. |
| Histórico ApplicationExitInfo | Não localizado | MainActivity/ProbeActivity não consultam histórico. |
| Exportar ZIP | Ausente | MainActivity exporta apenas cars-startup.txt. |
| [DSOUND-STREAM] | Ausente no backend consultado | Restaurar buffer, play, write, locks/unlocks_since_report, last_unlock_age_ms, bytes_written, identical_bytes, wraps, missed_callbacks. |
| [DSOUND-THREAD] | Ausente | Restaurar tid, state, eip, last_run_age_ms, handles. |
| [GUEST-WAIT] | Ausente em hle_win32.cpp | Restaurar handles, tipo, estado, retorno e tempo bloqueado; não alterar semântica de espera antes de diagnóstico novo. |
| Overlay FPS e controles | Presente | ProbeActivity: overlay Xbox/teclado, FPS a 540p. |
| [PACE] adaptativo | Parcial | bridge.cpp: 30 FPS / 15 FPS em temperatura moderada; falta adaptação por FPS e telemetria por fase. |
| Build local | Parcial | android/cars-probe/build.py aceita --private-game e cobertura verificada; proíbe build privada no Actions. Faltam wrappers .sh/.ps1, verificação do hash esperado e validação local completa. |
| Publicação | Parcial | phase1.yml protege job proprietário por privacidade; cars-local-apk.yml usa fixture sintética. O runner legado cars-full-data-test.yml não tinha guarda de privacidade no job: incluída neste patch. Não executar runner legado. |

## Primeiro patch
A fatia de 2 ms é checada em GetCurrentPosition antes do mutex de áudio. O scheduler registra o início de cada fatia e limpa o callback ao destruir. O smoke test usa uma thread que consulta o checkpoint em laço sem Sleep até a principal retomar e confirmar o progresso. É uma regressão de passagem de bastão, não o teste de PCM/90% por 5 segundos. Não modifica Wait*, prioridade, mixer nem proteção.

## Próximos passos
Restaurar diagnósticos com formatos exatos, exportar ZIP e pedir nova sessão ao dono antes de qualquer outra alteração de áudio/escalonamento. A base relatada de 158157 entradas/417 pendências não foi reproduzida. Não ampliar sementes antes do gate monotônico e não admitir código alterado em execução. APK, corrida, áudio e FPS não validados nesta recuperação.
