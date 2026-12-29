# KNOWN ISSUES — Open Mouse

| ID | Symptôme | Reproduction | Cause racine | Fichiers concernés | Statut |
|---|---|---|---|---|---|
| `KI-001` | Certaines souris Logitech utilisent des Feature IDs différents pour la batterie (`0x1000` vs `0x1004`) ou le polling rate (`0x8060` vs `0x8061`). | Tester sur différents modèles Logitech. | Variations entre générations de firmware HID++ 2.0. | `src/core/hidpp/` | `OPEN` |
| `KI-002` | Le mode mémoire interne (Onboard Memory) désactive parfois les notifications logicielles de certains boutons tant que le mode host n'est pas actif. | Activer le mode onboard vs host. | Comportement natif du firmware Logitech. | `src/core/onboard/` | `INVESTIGATING` |
| `KI-003` | `set_dpi` (`0x2202`) / `set_report_rate_hz` (`0x8061`) renvoyaient `err=5 (NOT_ALLOWED)` en mode Onboard (`0x8100 mode=1`). | Modifier DPI ou Polling Rate après un bind matériel. | Le firmware bloque les écritures RAM live en mode Onboard. Fallback ajouté vers la mise à jour directe du secteur `0x0001` + CRC-16 CCITT. | `src/core/hidpp.cpp` | `FIXED (UNVERIFIED)` |
| `KI-004` | Macros `0x8100` : absence des opcodes Hold (`0x02`) / Toggle (`0x03`) et rechargement du profil après flash d'un secteur macro. | Flasher une macro puis appuyer sur le bouton assigné. | `flash_named_macro` n'émettait pas `0x02`/`0x03` et `write_onboard_macro` ne réactivait pas le profil 1. | `src/core/hidpp.cpp`, `src/ui/vulkan_gui.cpp` | `FIXED (UNVERIFIED)` |


- tout le system macro ne marche pas
- app problem de lag/performance(surement debug exesif de chose deja regler pas retirer juste ne plus call certaine partie debug pour pouvoir reactiver facilement0)
- le nombre battery stray window trop petit faudrai vraiment prenne plus espace possible 
- les boutton g8/g7 son inverser avec boutton molette droite et gauche
- le tester polling rate est constent donc consomme pour rien non vraiment juste click commence et 10 sec test et du coup tu aura tout precis 2 premiere second compe pas vu preparation humaine
