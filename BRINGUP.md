# Inicialização do Cars no Linux x64

| Falha observada | Correção | Commit | Progresso verificado |
| --- | --- | --- | --- |
| `GetVersionExA` ausente | Perfil Windows XP SP3 | `f5c50122be19` | CRT chamou `GetVersionExA` com 148 bytes e avançou até `GetModuleHandleA`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46155088414) |
| `GetModuleHandleA` ausente | Módulos e processo Win32, com tabela de imports | `75f3e51f0be0` | Retornou a base `0x400000` e avançou até `HeapCreate`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46155956934/artifacts/15268165339) |
| Falta de registro do estado | Consultas de processo e até 200 chamadas no ZIP | `67399670b53e` | Passou por `GetModuleHandleA` e registrou a parada em `HeapCreate`, EIP `0x691563`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46156325919/artifacts/15267762517) |
| `HeapCreate` ausente | Família Heap sobre memória convidada | `7c9946530f61` | Parou em `AND [ebp-4], 0`, EIP `0x69BAD2`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46156489023/artifacts/15268240182) |
| `AND` em memória | Família ALU binária em memória | `e1313a6e6a6c` | Passou pelo AND e tentou chamar indiretamente `0x69BA76`, que não estava na descoberta estática. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46156764330/artifacts/15267818341) |
| Export `InitializeCriticalSectionAndSpinCount` ausente | Seções críticas com mutex recursivo | `3b6348944f11` | Inicializou as seções e tentou chamar o alvo indireto `0x692E14` durante a seleção Fls/Tls. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46156862716/artifacts/15267589337) |
| Alvo indireto `0x692E14` ausente | Seed da descoberta, ambiente e Tls* no TEB | `b82870a199e2` | Passou por `TlsAlloc`, `TlsSetValue` e `GetStartupInfoA`; parou em `GetStdHandle`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46157166497/artifacts/15267639515) |
| `GetStdHandle` ausente | Handles padrão e `GetFileType` | `c452e88574f9` | Passou por `GetStdHandle` e `GetFileType`, parou em `INC [esi+8]`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46157427870/artifacts/15267824626) |
| `INC` em memória | Família unária de ALU; endereço do RET da fixture corrigido em commit separado | `3e1a2fa863c6` | Passou pelos 3 handles, leu o ambiente em UTF-16 e parou em `WideCharToMultiByte`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46157549225/artifacts/15268840289) |
| `WideCharToMultiByte` ausente | Conversões ANSI/OEM, GetACP e GetCPInfo | `d31a9473059b` | Converteu o ambiente, leu a página de código do CRT e parou em `STOSD` no EIP `0x697308`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46157883339/artifacts/15268811143) |
