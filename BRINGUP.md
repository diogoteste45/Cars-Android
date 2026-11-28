# Inicialização do Cars no Linux x64

| Falha observada | Correção | Commit | Progresso verificado |
| --- | --- | --- | --- |
| `GetVersionExA` ausente | Perfil Windows XP SP3 | `f5c50122be19` | CRT chamou `GetVersionExA` com 148 bytes e avançou até `GetModuleHandleA`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46155088414) |
| `GetModuleHandleA` ausente | Módulos e processo Win32, com tabela de imports | `75f3e51f0be0` | Retornou a base `0x400000` e avançou até `HeapCreate`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46155956934/artifacts/15268165339) |
