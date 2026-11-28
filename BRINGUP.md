# Inicialização do Cars no Linux x64

| Falha observada | Correção | Commit | Progresso verificado |
| --- | --- | --- | --- |
| `GetVersionExA` ausente | Perfil Windows XP SP3 | `f5c50122be19` | CRT chamou `GetVersionExA` com 148 bytes e avançou até `GetModuleHandleA`. [Log](https://github.com/diogoteste45/DFDRecomp/actions/runs/46155088414) |
