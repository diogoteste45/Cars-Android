# Dependências externas
Execute `cmake -P scripts/deps.cmake` na raiz para adicionar os submódulos fixados. As fontes e licenças originais serão obtidas dos respectivos repositórios Git.

- Berkeley SoftFloat Release 3e, commit afdc157e71f0d97508301ac0965defead49c679b, [BSD-3-Clause terms](https://github.com/ucb-bar/berkeley-softfloat-3/blob/afdc157e71f0d97508301ac0965defead49c679b/COPYING.txt). ARM64 uses the 8086-SSE specialization, thread-local rounding and flags. Upstream source and notice fetched unchanged; APK diagnostic includes the notice. Transcendentals are not provided by SoftFloat and remain explicit traps.
