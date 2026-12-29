# Open G HUB — Remplacement Logitech G HUB (C++20 + Vulkan)

## Notes & Objectifs Utilisateur (Inviolable)
- **But** : Remplacer complètement Logitech G HUB (instable, qui casse tout le temps et se met à jour sans cesse) par une application PC autonome, portable et **zéro dépendance** à G HUB (si une DLL est strictement nécessaire, elle est embarquée localement avec l'app).
- **Matériel cible principal** : Logitech **G502 X Lightspeed / Superlight**, conçu de manière générique via HID++ 2.0 pour que la plupart des souris Logitech fonctionnent.
- **Tests directs** : La souris étant déjà connectée, les tests matériels peuvent être exécutés directement et itérativement jusqu'à fonctionnement complet.
- **Communication** : Directe via **HID / HID++ 2.0** (APIs Windows natives `hid.dll` / `setupapi.dll`). Aucun service G HUB requis.
- **Fonctionnalités & Firmware** :
  - DPI, Polling Rate, Remapping de boutons, Macros, Niveau de batterie, RGB, Mémoire interne (onboard memory).
  - Sauvegarde directe dans la souris / firmware (pour que tout fonctionne même sans l'app ouverte) + sauvegarde des profils dans l'app en **JSON/INI** (notamment pour le switch automatique par application/jeu que le firmware ne gère pas seul).
- **Extension Bridge / Overlay personnalisable** :
  - Remplace et améliore *Open Mouse Bridge* qui manque de paramétrage.
  - Contrôle précis de l'affichage : position configurable (ex. bas droite ou ailleurs), afficher la batterie avec ou sans chiffre (%), ou ne pas l'afficher du tout.
  - Actions configurables en cas de batterie faible/vide.
- **Stack** : **C++20** + **UI Web (Vulkan)** + récupération des **images de preview souris depuis GitHub** pour le bind visuel des boutons.

---

## Fonctionnalités Implémentées
- **Protocole HID++ 2.0 natif** (`hid.dll` / `setupapi.dll`) : découverte automatique des 29 features, lecture batterie (`0x1004`), DPI (`0x2202` + mémoire interne `0x8100`), Polling Rate (`0x8061`), Firmware Info (`0x0003`).
- **Mémoire Interne (`0x8100`)** : écriture/lecture des 11 boutons et des 5 paliers DPI dans le secteur `0x0001` avec vérification et recalcul **CRC-16 CCITT**, plus réinitialisation usine depuis la ROM (`0x0101`).
- **Interface Vulkan + ImGui** : barre de titre sombre DWM, vues officielles G502 X (Haut / Côté Gauche), éditeur DPI 5 slots (`Slots` / `Single`), popup Bind catégorisé (`Lettres`, `Chiffres`, `F1–F24`, `Contrôle`, `Flèches`, `Média`, `Souris & DPI`, `Navigation`, `Macros`), persistance de l'état GUI dans `config.ini`.
- **Moteur de Macros** : onglet dédié (`record`, `add key`, `add delay`, mode `advanced delay / press hold`, 3 modes *Une fois / Maintenir / Bascule*, persistance `macros.ini`).
- **Icône Barre des Tâches & Alerte Batterie** : icône batterie dynamique en bas à droite (avec ou sans `%`) + alerte sonore (`.wav` ou bip système).

## Carte des Fichiers
- `src/main.cpp` — Point d'entrée, mutex single-instance et options CLI (`--probe`, `--test-hw`, `--dump-profile`, `--reset-lmb`, `--factory-reset`).
- `src/platform/win_hid.hpp`, `src/platform/win_hid.cpp` — Énumération et I/O HID Windows natives.
- `src/platform/overlay_tray.hpp`, `src/platform/overlay_tray.cpp` — Icône barre des tâches (`Shell_NotifyIconA`) et alerte sonore (`PlaySoundA`).
- `src/core/hidpp.hpp`, `src/core/hidpp.cpp` — Protocole HID++ 2.0, gestion `0x8100`, CRC-16 CCITT, `factory_reset_onboard_profile0()`.
- `src/features/button_remapper.hpp`, `src/features/button_remapper.cpp` — Mapping AZERTY/USB HID (`F1–F24`, touches étendues, média, DPI).
- `src/features/macro_engine.hpp`, `src/features/macro_engine.cpp` — Moteur de macros (`WH_KEYBOARD_LL` + `SendInput` + `macros.ini`).
- `src/features/profile_manager.hpp`, `src/features/profile_manager.cpp` — Persistance des profils et configuration (`config.ini`, `profiles/`).
- `src/ui/vulkan_gui.hpp`, `src/ui/vulkan_gui.cpp`, `src/ui/ui_widgets.hpp`, `src/ui/ui_widgets.cpp` — Interface Vulkan + ImGui.
- `src/api/local_server.hpp`, `src/api/local_server.cpp` — Serveur API local (`127.0.0.1:37420`).
- `TODO.md`, `KNOWN_ISSUES.md` — Suivi des tâches et anomalies connues.

## Commandes de Build & CLI
```powershell
# Configuration & compilation Release (Visual Studio 2022 / CMake)
cmake -B build -S .
cmake --build build --config Release

# Diagnostics & maintenance CLI
.\build\Release\OpenMouse.exe --probe
.\build\Release\OpenMouse.exe --test-hw
.\build\Release\OpenMouse.exe --dump-profile
.\build\Release\OpenMouse.exe --reset-lmb
.\build\Release\OpenMouse.exe --factory-reset
```
