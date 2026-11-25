# Phase 5 recon: what the lab phones already have for native-app connectors

> Date: 2026-11-24 · Read-only (`ls`, `dpkg`, `plutil` on Info.plist). No message, call or contact
> data was opened. Feeds research/05 (native connectors) and research/06 (call forwarding).

| | 4S, iOS 6.1.3 | 5s, iOS 12.4.8 |
|---|---|---|
| **Messages** private frameworks | ChatKit, IMCore, IMDaemonCore, IMFoundation | same |
| **Calls** | CoreTelephony, TelephonyUtilities | + CallKit, CallHistory |
| **Notifications / media** | BulletinBoard, MediaRemote (present on 6, research/04 had it as unknown) | same |
| **Contacts** | AddressBook | AddressBook + Contacts |
| Data stores present | `SMS/sms.db`, `AddressBook/AddressBook.sqlitedb` | + `CallHistoryDB/CallHistory.storedata` |
| Messaging / VoIP apps | **Messenger 111.0** (`com.facebook.Messenger`, `MinimumOSVersion` patched to 5.0), Facebook 11.0, **Onegram 1.4.2** (`dev.IllyaGIF.Onegram`, a community legacy Telegram client) | none |
| Relevant packages | BTstack 1.1-1 (`ch.ringwald.btstack`), Flipswitch 1.0.16, RocketBootstrap | mobilesubstrate 0.9.7113 only (no Activator, no Flipswitch) |

Takeaways:
- The private APIs needed for Messages, Phone and notifications exist on **both** versions, so a
  connector inside our existing agent/daemon is possible on 6 and 12 (details per API in
  research/05).
- The user's fleet already relies on community legacy clients (patched Messenger, Onegram). For
  calls through such apps, whether they still connect to their servers matters more than the
  iOS version (research/06).
- BTstack on the 4S makes the Bluetooth hands-free route worth checking (research/06).
