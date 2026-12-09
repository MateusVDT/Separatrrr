# Separatrrr

[English](README.md) · [Português (BR)](README.pt-BR.md) · **Français**

![Capture d'écran de Separatrrr](screenshot.png)

Separatrrr est un séparateur de fichiers pour Windows. Il parcourt un dossier, filtre les fichiers par nom, dossier et type, signale les doublons et les fichiers obligatoires manquants, puis copie le résultat vers un dossier cible.

L'interface est réalisée avec [Dear ImGui](https://github.com/ocornut/imgui) (Win32 + DirectX 11).

## Fonctionnalités

- Recherche récursive dans un dossier, avec possibilité d'annuler.
- Filtres par nom de fichier, chemin du dossier et type de fichier obligatoire, avec les modes *Contient (Inclusif)*, *Contient (Exclusif)* et *Ne contient pas*.
- Préréglages de filtres enregistrés au format CSV (`filter*.csv`), avec importation, exportation et suppression.
- Liste de référence au format CSV : les fichiers attendus sont comparés au dossier analysé.
- Avertissements pour les fichiers en double et les fichiers obligatoires manquants, avec exportation au format CSV.
- Choix, fichier par fichier, des éléments à copier (colonne *Copier*).
- Exportation en arrière-plan, avec barre de progression, bouton d'annulation et rapport d'erreurs par fichier.

## Langue et thème

Lors du premier lancement, Separatrrr détecte les paramètres de votre système :

- **Langue :** portugais si Windows est en portugais, français si Windows est en français, anglais pour toute autre langue.
- **Thème :** sombre ou clair, selon le paramètre « Mode d'application » de Windows.

Vous pouvez modifier les deux à tout moment avec les menus déroulants en bas à droite de la fenêtre. Votre choix est enregistré dans `Separatrrr.ini`, à côté de l'exécutable, et remplace la détection automatique.

## Compilation (Code::Blocks)

1. Prérequis : Code::Blocks avec le compilateur **GNU GCC (MinGW)** et Windows 8.1 ou une version ultérieure.
2. Ouvrez `Separatrrr.cbp`.
3. Sélectionnez la cible **Release** et cliquez sur *Build*.
4. L'exécutable est créé dans `bin/Release/Separatrrr.exe`.

Compilez depuis le dossier du projet : l'icône est référencée sous le chemin `src/app.ico`.

L'exécutable est **portable** : il est lié statiquement et ne dépend que de DLL déjà fournies avec Windows. Copiez-le dans n'importe quel dossier pour l'exécuter. Les préréglages, `Separatrrr.ini` et les avertissements exportés sont enregistrés à côté du `.exe`.

## Structure du projet

```
src/main.cpp        logique et interface
src/i18n.h          traductions (EN-US, PT-BR, FR-FR)
src/resources.rc    icône et informations de version
src/app.ico         icône de l'application
imgui/              Dear ImGui (inclus)
exemplo_teste/      dossier d'exemple pour les tests
Separatrrr.cbp      projet Code::Blocks
```

## Test rapide

1. Dans *Dossier de Recherche*, choisissez `exemplo_teste/projeto`.
2. Cliquez sur *Rechercher*.
3. Dans *Liste de Fichiers*, choisissez `exemplo_teste/projeto/lista.csv` et activez *Choisir l'en-tête de liste* (colonne `Nome`).
4. Les avertissements affichent les doublons (`suporte.step`, `eixo.step`) et les fichiers obligatoires manquants.
5. Décochez des éléments dans la colonne *Copier* et cliquez sur *Exporter vers Cible*.

## Licence

Ce projet est placé dans le domaine public sous la licence [Unlicense](UNLICENSE).

Dear ImGui, inclus dans `imgui/`, est distribué sous licence MIT. Voir `imgui/LICENSE.txt`.
