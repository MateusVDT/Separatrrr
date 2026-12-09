# Separatrrr

[English](README.md) · **Português (BR)** · [Français](README.fr.md)

![Captura de tela do Separatrrr](screenshot.png)

O Separatrrr é um separador de arquivos para Windows. Ele varre uma pasta, filtra os arquivos por nome, pasta e tipo, avisa sobre arquivos duplicados e obrigatórios ausentes, e copia o resultado para uma pasta de destino.

A interface é feita com [Dear ImGui](https://github.com/ocornut/imgui) (Win32 + DirectX 11).

## Recursos

- Busca recursiva em uma pasta, com opção de cancelar.
- Filtros por nome de arquivo, caminho da pasta e tipo obrigatório, com os modos *Contém (Inclusivo)*, *Contém (Exclusivo)* e *Não Contém*.
- Presets de filtro salvos em CSV (`filter*.csv`), com importar, exportar e excluir.
- Lista de referência em CSV: os arquivos esperados são comparados com a pasta pesquisada.
- Avisos de arquivos duplicados e de arquivos obrigatórios ausentes, com exportação para CSV.
- Escolha, arquivo a arquivo, quais itens copiar (coluna *Copiar*).
- Exportação em segundo plano, com barra de progresso, botão de cancelar e relatório de erros por arquivo.

## Idioma e tema

Na primeira execução, o Separatrrr detecta as configurações do seu sistema:

- **Idioma:** português se o Windows estiver em português, francês se estiver em francês, e inglês para qualquer outro idioma.
- **Tema:** escuro ou claro, seguindo a opção "Modo do aplicativo" do Windows.

Você pode alterar os dois a qualquer momento pelos menus no canto inferior direito da janela. A escolha é salva em `Separatrrr.ini`, ao lado do executável, e tem prioridade sobre a detecção automática.

## Compilar (Code::Blocks)

1. Requisitos: Code::Blocks com o compilador **GNU GCC (MinGW)** e Windows 8.1 ou superior.
2. Abra o arquivo `Separatrrr.cbp`.
3. Escolha o target **Release** e clique em *Build*.
4. O executável será criado em `bin/Release/Separatrrr.exe`.

Execute o build a partir da pasta do projeto: o ícone é referenciado como `src/app.ico`.

O executável é **portátil**: é linkado estaticamente e depende apenas de DLLs que já vêm com o Windows. Basta copiá-lo para qualquer pasta. Presets, `Separatrrr.ini` e avisos exportados ficam ao lado do `.exe`.

## Estrutura do projeto

```
src/main.cpp        lógica e interface
src/i18n.h          traduções (EN-US, PT-BR, FR-FR)
src/resources.rc    ícone e informações de versão
src/app.ico         ícone do programa
imgui/              Dear ImGui (incluído no projeto)
exemplo_teste/      pasta de exemplo para testes
Separatrrr.cbp      projeto do Code::Blocks
```

## Teste rápido

1. Em *Pasta de Busca*, escolha `exemplo_teste/projeto`.
2. Clique em *Pesquisar Arquivos*.
3. Em *Lista de Arquivos*, escolha `exemplo_teste/projeto/lista.csv` e ative *Escolher cabeçalho da lista* (coluna `Nome`).
4. Os avisos mostram os duplicados (`suporte.step`, `eixo.step`) e os arquivos obrigatórios ausentes.
5. Desmarque itens na coluna *Copiar* e clique em *Exportar para Destino*.

## Licença

Este projeto está em domínio público sob a licença [Unlicense](UNLICENSE).

O Dear ImGui, incluído em `imgui/`, é distribuído sob a licença MIT. Veja `imgui/LICENSE.txt`.
