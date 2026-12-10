# Conversa em português (gato)

Este MOD adiciona conversa por voz em português do Brasil ao Stack-chan e usa a face de gato como padrão do aplicativo.

| Modo | Como usar |
| --- | --- |
| **Desligada** | Encerra a conversa e libera o microfone e o alto-falante. |
| **Cascata** | Segure o botão A (ou o botão na tela) enquanto fala. Ao soltar, o Whisper transcreve em português, o modelo responde e a fala é sintetizada. |
| **Live WebRTC** | Abra a gaveta e ative **Conversa OpenAI**. Fale normalmente depois de conectar. Também há mudo do microfone e, em hosts compatíveis, ativação por palavra-chave. |

## Configuração

Use um firmware com microfone, alto-falante e rede funcionando. Configure a preferência `ai.token` do host com uma chave da OpenAI. O modo Cascata usa `ai.model` e `ai.voice` quando definidos; o padrão deste MOD é a voz `nova` e o idioma `pt` no Whisper. O texto de `ai.context`, quando presente, é anexado às instruções do assistente.

O modo Live WebRTC exige um host compilado com o provedor WebRTC nativo. As instruções, o modelo e a voz ficam em [manifest.json](./manifest.json). Para trocar a chave do Live ou ativar as reações de decisão, copie [manifest.local.example.json](./manifest.local.example.json) para `manifest.local.json` e compile esse manifesto. Nunca publique uma chave dentro de um arquivo XSA.

## Compilar e instalar

Execute os comandos a partir de `firmware/`:

```sh
npm run mod:build -- mods/examples/ptbr_cat_voice/manifest.json
npm run mod -- mods/examples/ptbr_cat_voice/manifest.json
```

O primeiro comando gera o pacote XSA. O segundo envia o MOD para o dispositivo que já tem o firmware do host instalado. Consulte o guia principal em [README.pt-BR.md](../../../../README.pt-BR.md).
