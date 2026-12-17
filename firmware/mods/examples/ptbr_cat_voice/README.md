# Conversa por voz em português (gato) — Google Gemini Live

Este MOD adiciona conversa por voz em português do Brasil ao Stack-chan usando o **Google Gemini Live**
(voz-para-voz: ouve, pensa e responde com voz, tudo numa conexão). A face de gato e o menu em português
são o padrão do aplicativo.

| Modo | Como usar |
| --- | --- |
| **Desligada** | Encerra a conversa e libera o microfone e o alto-falante. |
| **Conversa Gemini** | Na gaveta, ative **Conversa com IA → Conversa Gemini** e depois o botão **Conversa Gemini**. Fale normalmente. Há também **Silenciar microfone**. |

Durante a conversa:

- O balão de status some sozinho depois de cerca de 15 segundos.
- Um ícone de microfone aparece no canto superior esquerdo enquanto o microfone está ouvindo (some quando o gato está respondendo ou quando o microfone está silenciado).
- Tocar na tela enquanto o gato está respondendo interrompe a resposta, deixa a barra do topo fechada e reconecta a sessão com o microfone ligado.

## Configuração

Use um firmware com microfone, alto-falante e rede funcionando. Configure a preferência **`ai.token`** do
host com a sua **chave de API do Google AI Studio (Gemini)** — gratuita em <https://aistudio.google.com/apikey>.
O modelo e a voz ficam em [manifest.json](./manifest.json) (`geminiLive.model` e `geminiLive.voice`).

Para trocar a chave sem usar a preferência, copie [manifest.local.example.json](./manifest.local.example.json)
para `manifest.local.json` e compile esse manifesto. Nunca publique uma chave dentro de um arquivo XSA.

## Compilar e instalar

Execute os comandos a partir de `firmware/`:

```sh
npm run mod:build -- mods/examples/ptbr_cat_voice/manifest.json
npm run mod -- mods/examples/ptbr_cat_voice/manifest.json
```

O primeiro comando gera o pacote XSA. O segundo envia o MOD para o dispositivo que já tem o firmware do
host instalado. Consulte o guia principal em [README.pt-BR.md](../../../../README.pt-BR.md).
