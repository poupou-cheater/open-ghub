# TODO — Open Mouse

## Phase 1 : Audit & Planification (En cours)
- [x] Création des fichiers de suivi (`README.md`, `TODO.md`, `KNOWN_ISSUES.md`, `docs/PLAN_FINAL.md`).
- [ ] Validation du plan final par l'utilisateur.
- [ ] Vérification de l'environnement de build (MSVC / CMake / Ninja / WebView2 ou serveur local).
- [ ] Détection et audit de la souris connectée (G502 X) via HID Windows (VID `046D`, PID, interfaces HID++, Feature Set).

## Phase 2 : Noyau HID++ 2.0 (C++20)
- [x] Couche `platform/win_hid` : énumération des périphériques Logitech (`hid.dll`, `setupapi.dll`), lecture/écriture de rapports HID courts (7 octets) et longs (20 octets).
- [x] Couche `core/hidpp` : découverte des Features HID++ 2.0 (`IRoot` `0x0000`, `IFeatureSet` `0x0001`).
- [x] Implémentation des features principales :
  - [x] Batterie (`0x1000` / `0x1004` Unified Battery).
  - [x] DPI (`0x2201` / `0x2202` Extended Adjustable DPI).
  - [x] Polling Rate (`0x8060` / `0x8061` Extended Report Rate).
  - [x] Mémoire interne (`0x8100` Onboard Profiles).

## Phase 3 : Profils, Macros, Overlay & GUI Vulkan
- [x] Moteur de profils INI + détection de fenêtre active.
- [x] Moteur de macros (`SendInput`).
- [x] Widget / Overlay Windows personnalisable (position, %, seuil batterie faible + action) + icône Tray.
- [x] GUI native **C++20 + Vulkan (volk + Dear ImGui)** + serveur Web local (`ui/`).

## Phase 4 : Interface Web & Assets
- [ ] Serveur local (HTTP + WebSocket) ou WebView2 embarqué.
- [ ] UI Web moderne avec schéma interactif de la G502 X pour le remapping des boutons.
- [ ] Tests complets en conditions réelles sur la souris connectée.
