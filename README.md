# Nomade3DS

Navigateur web homebrew pour Nintendo 3DS, avec un JavaScript limité (désactivé par défaut).

## Installation

1. Copier `nomade3ds.3dsx` dans le dossier `/3ds/` de la carte SD.
2. Le lancer depuis le Homebrew Launcher, Wi-Fi activé.
3. Vérifier la date de la console : une date fausse fait échouer le HTTPS.

Réglages, favoris et cookies sont dans `/3ds/nomade3ds/`.

**Langue / Language** : français ou anglais, dans Menu → Paramètres →
« Langue / Language ». L'application démarre en anglais.

## Écrans

- **Haut** : la page.
- **Bas** : précédent, suivant, adresse (avec recharger/arrêter), mode, menu ;
  puis la zone d'action selon le mode.

| Mode   | Zone tactile                                                        |
|--------|---------------------------------------------------------------------|
| Scroll | Miroir de la page : glisser pour défiler, toucher un lien ou champ  |
| Texte  | Glisser pour sélectionner des mots, puis Copier ou Chercher         |
| Zoom   | Vue d'ensemble avec cadre à déplacer, boutons − / + / 100 %         |

Le texte copié se colle avec le bouton « Coller » du clavier.

Les deux écrans se suivent, à la même échelle. Une page s'ouvre sur l'écran tactile, pour
pouvoir toucher son début ; en faisant défiler, elle remonte sur l'écran du haut.

## Boutons

| Bouton            | Action                                       |
|-------------------|----------------------------------------------|
| Stick             | Défiler                                      |
| Croix haut/bas    | Défiler (en mode Zoom : zoomer)              |
| Croix gauche/droite | Page d'écran précédente / suivante         |
| L / R             | Précédent / suivant                          |
| ZL / ZR           | Dézoomer / zoomer (New 3DS)                  |
| SELECT            | Changer de mode                              |
| X ou START        | Menu                                         |
| Y                 | Saisir une adresse                           |
| B                 | Arrêter, désélectionner, ou revenir          |

## Limites

- JavaScript limité (Paramètres → JavaScript, désactivé par défaut) : menus, boutons,
  contenus simples, données lues par `fetch` pendant le chargement (lecture seule,
  10 requêtes au plus). Les sites bâtis avec React, Vue, etc. restent souvent vides : pas
  de `XMLHttpRequest`, de modules, de canvas ni d'animations. Un script trop long ou trop gourmand est interrompu.
- TLS 1.2 au maximum (mbedTLS 2.28) : un site exigeant TLS 1.3 est refusé.
- CSS partiel. Pris en charge : marges, bordures, largeurs, flottants,
  `inline-block`, flexbox, grille simple, variables et `calc()`. Non pris en charge :
  positionnement absolu, hauteurs, images de fond, coins arrondis, animations,
  pseudo-classes et pseudo-éléments (`:first-child`, `::before`…).
- Les grandes marges et les colonnes d'un site de bureau sont réduites ou empilées.
- Images PNG, JPEG et GIF fixe ; ni WebP ni SVG.
- Pas de téléchargement de fichiers, d'audio ni de vidéo.
- Page HTML tronquée à 1 Mo ; 3 onglets au plus gardés en mémoire (les autres
  sont rechargés).

## Compiler

Avec Docker :

```bash
make docker
```

Avec devkitPro installé (`3ds-dev`, `3ds-curl`, `3ds-mbedtls`, `3ds-zlib`,
`3ds-libpng`, `3ds-libjpeg-turbo`, `3ds-giflib`) :

```bash
make
```

### Fichier .cia (menu HOME)

Après la compilation, avec `makerom` et `bannertool` installés :

```
tools/make-cia.sh
```

Le `.cia` s'installe avec FBI sur une console à firmware personnalisé (Luma3DS),
puis se lance depuis le menu HOME. Les réglages sont les mêmes qu'avec le `.3dsx`.

## Développer sur PC

`make -C tests` teste le moteur. `make -C host` construit un simulateur qui
exécute la vraie interface et capture les deux écrans (commandes décrites en
tête de `host/sim.cpp`). Le rendu citro2d (`source/platform/3ds/`) n'est pas
couvert par le simulateur.

`romfs/cacert.pem` est le paquet de certificats racine de Mozilla (certifi).

## Historique

Menu → Historique : les 100 dernières pages, gardées dans `history.txt` sur la carte SD.
La croix retire une entrée ; « Effacer les cookies et l'historique » (Paramètres) vide tout.

## Composants tiers

JavaScript : moteur [QuickJS-ng](https://github.com/quickjs-ng/quickjs) 0.10.1, licence MIT
(`third_party/quickjs/LICENSE`).

Dessins SVG : [nanosvg](https://github.com/memononen/nanosvg), licence zlib
(`third_party/nanosvg/LICENSE.txt`). Masques, découpages et motifs ne sont pas rendus.

## En cas de problème

Le fichier `sdmc:/3ds/nomade3ds/log.txt` note les téléchargements faits par les scripts, leurs
erreurs, les appuis et la durée des actions. Il repart de zéro à chaque lancement.

## Licence
Code sous licence [MIT](LICENSE). Les bibliothèques de `third_party/` gardent leurs propres licences (voir ci-dessus).
