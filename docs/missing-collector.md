# Coletor de instruções e chamadas ausentes

No launcher de diagnóstico, marque **Coletar instruções ausentes (experimental)** e execute com Vulkan. Exporte o ZIP ao terminar. O arquivo `vulkan-run/missing-items.log` contém a primeira ocorrência de cada forma x86 ou assinatura por sessão. As mesmas linhas saem em `adb logcat -s CARS_MISSING:W`.

No host, inicie o runtime com `CARS_MISSING_COLLECTOR=/caminho/missing-items.log`. O AOT em modo de blocos precisa ser regenerado para encaminhar os traps emitidos pela macro T ao interpretador no modo coletor.

O modo tenta interpretar as lacunas do AOT e avança sobre certas instruções de dados ausentes pelo tamanho decodificado. Os imports com ABI cadastrada usam o retorno de diagnóstico existente e registram `ERROR_CALL_NOT_IMPLEMENTED`. Os stubs D3D9 de SetClipPlane, SetPaletteEntries e SetCurrentTexturePalette retornam S_OK no modo coletor. Chamadas sem retorno de diagnóstico cadastrado e instruções cuja continuação não pode ser determinada ainda encerram o convidado. Pular operações pode mudar registradores, flags, pilha x87 e dados esperados pelo jogo. O modo coleta ocorrências do caminho que a sessão conseguiu percorrer.

## Varredura local

```sh
python -m pip install pefile capstone
cmake -S . -B build
cmake --build build --config Release --target carsrecomp
python tools/scan_missing_x86.py /caminho/Cars.exe --carsrecomp build/carsrecomp > missing-static.tsv
```

No Visual Studio, use o caminho do binário da configuração escolhida, normalmente `build/Release/carsrecomp.exe`. A varredura usa Capstone sobre as seções executáveis e consulta a mesma tabela de formas Zydis do interpretador. Ela pode interpretar dados embutidos como código e não vê código gerado durante a execução. Para comparar com o emissor AOT, consulte também `instruction-census.tsv` da geração normal. Mantenha relatórios que contenham bytes do jogo no ambiente privado.
