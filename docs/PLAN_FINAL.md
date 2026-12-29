# Plan Final & Architecture — Open Mouse

## 1. Principes Directeurs
- **Zéro dépendance G HUB** : Communication directe avec le matériel via l'API HID de Windows (`hid.dll`, `setupapi.dll`).
- **Portabilité** : Un exécutable C++20 léger + dossier `ui/` (ou ressources embarquées) + fichiers de config `profiles/*.json` / `config.ini`.
- **Sandbox** : Non nécessaire pour l'exécution. G HUB dans une Sandbox ne sera utilisé *que* si une feature spécifique du firmware G502 X nécessite une capture USB/HID pour être rétro-ingénierée.

---

## 2. Protocole HID++ 2.0 (Logitech)
Les souris Logitech modernes (dont G502 X Lightspeed / Superlight) utilisent **HID++ 2.0** sur l'interface HID Vendor-Defined (`UsagePage = 0xFF00`).
- **Rapports** :
  - Court (`0x10`, 7 octets) : `[ReportID, DeviceIndex, FeatureIndex, FunctionID|SwID, Param0, Param1, Param2]`
  - Long (`0x11`, 20 octets) : `[ReportID, DeviceIndex, FeatureIndex, FunctionID|SwID, Param0..15]`
- **DeviceIndex** : `0xFF` pour connexion USB filaire directe, `0x01`..`0x06` pour les périphériques appairés sur un récepteur Lightspeed.
- **Découverte dynamique** :
  1. Appel `IRoot (0x0000)` -> `getFeatureIndex(FeatureID)` pour obtenir l'index dynamique de chaque fonctionnalité.
  2. Lecture de `IFeatureSet (0x0001)` pour lister toutes les capacités exactes du firmware connecté.

---

## 3. Modules C++20
1. `src/platform/` :
   - `WinHidDevice` : énumération VID `0x046D`, ouverture `CreateFile` en mode asynchrone/overlapped, lecture/écriture HID++.
   - `TrayIcon` & `OverlayWindow` : icône barre des tâches + fenêtre overlay transparente/click-through configurable (position, affichage batterie %, alerte batterie faible).
2. `src/core/` :
   - `HidppProtocol` : encodage/décodage des paquets `0x10`/`0x11`, gestion du `SwID` et timeouts.
   - `MouseDevice` : abstraction haut niveau (DPI, Polling Rate, Batterie, RGB, Boutons, Mémoire interne).
3. `src/features/` :
   - `ProfileManager` : sauvegarde/chargement JSON/INI, détection de processus actif (`GetForegroundWindow` -> `GetWindowThreadProcessId` -> nom `.exe`) pour auto-switch.
   - `MacroEngine` : exécution de séquences clavier/souris via `SendInput`.
4. `src/api/` :
   - Serveur HTTP + WebSocket léger (ou WebView2) exposant l'état temps réel (batterie, DPI actif, profil) et recevant les commandes de l'UI Web.

---

## 4. Interface Web (Vulkan) & Assets (`ui/`)
- Rendu Web UI (avec support **Vulkan**) et récupération des **images de preview des souris depuis GitHub** (ex. `libratbag` / `solaar` / dépôts open-source) pour afficher le schéma exact de la souris et binder les boutons visuellement.
- Onglets : **DPI & Capteur**, **Boutons & Macros**, **RGB**, **Mémoire Interne (Firmware)**, **Overlay & Bridge (Batterie / Position / Actions)**, **Profils (JSON/INI)**.
