# Native-app connectors (Messages, Phone, contacts, notifications) — research

Date: 2026-11-24 · Track 05 of the `mirror` research. It builds on
[04-beyond-mirroring.md](04-beyond-mirroring.md) (Activator, Flipswitch, MediaRemote, app list/launch,
BulletinBoard notifications, clipboard), which is not repeated here. Lab ground truth comes from
[spikes/P5-recon.md](../spikes/P5-recon.md). Call **audio** forwarding (VoIP apps, Bluetooth hands-free)
belongs to research/06.

**Tags:** **[confirmed: source]** = read in a primary or near-primary source · **[inferred]** = follows
from known behaviour, not verified on this fleet · **[unknown]** = not established. Fetch notes:
`theapplewiki.com` 403 (as in 04), `lists.apple.com` 502, the `kiwix.lema.org` SO mirror 401,
`idevice.ro` 403. Those facts come from search extracts and are marked "extract". Nothing was cloned,
built or run. Source files were read as text through the GitHub API.

## TL;DR

- **There is no ready connector for iOS 6.** The iOS 6/7 tools (Remote Messages, biteSMS, GrowlNotifier,
  pushNotify) are closed source, and the paid ones can't be bought any more (Cydia Store purchases
  ended in Dec 2018). **On iOS 12 a few exist** (SMServer CLI, WebMessage, Pusher, ForwardNotifier).
  Each one is a separate server with its own weak auth, and half of them have no licence. So they
  can be read and learned from, but not embedded.
- **The private APIs exist on both lab phones** (ChatKit, IMCore, CoreTelephony, TelephonyUtilities,
  BulletinBoard, AddressBook; measured in P5-recon). The recipes are public and recent (SMServer's
  IMCore guide, rpc-project's telephony module, Pusher's BBServer hooks). A connector inside
  `mirrord` plus the agent is a few days per area, not a research project.
- **Apple Continuity covers one pairing at best.** The relaying iPhone needs iOS 8.1+ and the other
  device iOS 8+, so only 5s host → iPad mini client qualifies. Even that depends on Apple still
  activating iMessage and FaceTime on iOS 8 in 2026 **[unknown]**.
- **Bluetooth profiles (HFP, PBAP, MAP, ANCS, AMS) are the wrong transport for mirror.** They only
  reach ~10 m, and the clients in the fleet can't play the car-kit role without replacing their
  Bluetooth stack. The 4S host on iOS 6 also has no ANCS. Phone Link and Intel Unison show the
  ceiling of this approach: no history, no groups, no MMS.

**Recommended Phase 5 build order:**

1. **Messages, read side + contacts.** `mirrord` opens `sms.db` and `AddressBook.sqlitedb` read-only
   and pushes new rows to the client. Effort S. Works on 6 and 12, needs no hooks, and gives the
   most value per day of work.
2. **Messages, send side.** iOS 12: the SpringBoard agent sends through IMCore (the SMServer
   recipe). iOS 6: a spike decides between IMCore in SpringBoard and ChatKit inside MobileSMS.
   Effort M.
3. **Phone control.** An incoming-call card with caller name, Decline/Answer/End, dial from
   contacts, and the call log. iOS 6: CoreTelephony C calls from `mirrord`. iOS 12: CallKit
   observer/controller or TUCallCenter from the agent. Effort S–M. The voice stays on the host
   (see research/06).
4. **Notification mirror for the remaining apps** (Messenger, Onegram, Mail…): a BBServer
   publish hook in the SpringBoard agent. Effort M. It needs a decision on D-3's "no hooks" rule.
5. **Continuity spike, 5s → iPad mini.** Zero code: if it works, calls and SMS on the iPad come for
   free on that one pair.

Don't build on Bluetooth profiles, Mac-hosted bridges (AirMessage, BlueBubbles), or the closed
tweaks.

---

## 1. Messages (SMS + iMessage)

### 1.1 Existing tools

| Tool | iOS | How it works | Licence / status | Use for mirror |
|---|---|---|---|---|
| **Remote Messages** (Beast Soft) | v2 = iOS 6, v3 = iOS 7 (+arm64), later 8–9 | Web UI served from the phone (port of your choice, e.g. 333), WebSockets, username/password; contacts and photos come from the device [confirmed: [iDB 2014](https://www.idownloadblog.com/2014/01/29/remote-messages-send-imessage-from-browser/), [iDB 2016](https://www.idownloadblog.com/2016/08/29/windows-client-imessage/); iOS 6 v2: extract, [idevice.ro](https://www.idevice.ro/en/2013/02/17/remote-messages-2-ios-6-iti-permite-sa-trimiti-imessagesms-uri-direct-de-pe-calculator-sau-o-tableta/)] | Closed, paid. Cydia Store purchases ended Dec 2018 [confirmed: [TechCrunch](https://techcrunch.com/2018/12/15/cydia-shuts-down-purchasing-mechanism-for-its-jailbreak-app-store/amp/)] | UX reference only |
| **biteSMS** | 4–7 (8.0 = iOS 7), gone by 9 | On-device Messages replacement with quick reply; not remote [confirmed: [iDB review](https://www.idownloadblog.com/2014/02/18/review-bitesms-for-ios-7/), [MacRumors](https://forums.macrumors.com/threads/anyone-else-still-running-bitesms.1930803)] | Closed, abandoned | None |
| **SMServer** + libsmserver | App: 13–14 (SwiftUI). **CLI build "SMServer12"** reported working on 12.5.3 and 10.3.3 (iPhone 5c, 32-bit) [confirmed: [issue #129](https://github.com/itsjunetime/smserver/issues/129)] | Root app: HTTPS + REST + WebSocket. Reads `sms.db` directly. Sends through a SpringBoard tweak over MRYIPC [confirmed: [README](https://raw.githubusercontent.com/itsjunetime/smserver/master/README.md), [IMCore guide](https://github.com/itsjunetime/smserver/blob/master/docs/IMCore_and_ChatKit.md)] | SMServer **GPL-3.0**, inactive. libsmserver **no licence**, last push 2022 [confirmed: GitHub API] | Best recipe source. Possible zero-code baseline on the 5s (after a scan) |
| SMServer12 fork (jsupa) | 12.5.8, 16 rootless | Wrapper scripts over USB/iproxy. Auth and TLS **disabled** by default [confirmed: [README](https://github.com/jsupa/smserver)] | No licence; active in 2026 | Proves the CLI still runs on 12.5.x |
| **WebMessage** (sgtaziz) | 12–14 ("12 not fully tested") | Tweak with REST + WebSocket, desktop clients, TLS with your own certificate [confirmed: [iDB](https://www.idownloadblog.com/2021/01/29/webmessage/), [depiction](https://sgtaziz.github.io/repo/depiction/web/com.sgtaziz.webmessage.html)] | **No licence**; tweak last push 2021 | Learn only |
| **Brooklyn** + mautrix-imessage | **iPhone 4S, iOS 8.4** (minimum and recommended). Deprecated when 32-bit support was dropped [confirmed: [mau.fi docs](https://docs.mau.fi/bridges/go/imessage/ios/setup.html)] | Entitled app + IMCore + the "Rubicon" capability tweak; Matrix bridge [confirmed: [repo](https://github.com/EthanRDoesMC/Brooklyn)] | AGPL-3.0, 2021 | Proves an IMCore client works on **armv7 iOS 8**. Its entitlement list is reusable knowledge |
| AirMessage / BlueBubbles | macOS servers | Drive Messages.app on a Mac [confirmed: [BlueBubbles docs](https://docs.bluebubbles.app/server), [AirMessage](https://www.github.com/airmessage/airmessage-server)] | Apache-2.0 | Not applicable: they need a Mac on the same Apple ID |

**Security review of what we read.** libsmserver registers `checkIfRunning:` on a public MRYIPC
center inside SpringBoard. It builds `sh -c "ps aux | grep %@"` from the caller's argument, so any
local process that reaches the center can run shell commands as `mobile` [confirmed: `Tweak.xm` lines
29 and 258–262]. SMServer's default password is `toor`. Running these next to mirror would bypass
mirror's pairing. That is one more reason to embed our own connector.

### 1.2 APIs per version

| Need | iOS 6 | iOS 7–8 | iOS 12 |
|---|---|---|---|
| History | `sms.db` present (P5-recon). The schema is message/handle/chat/`chat_message_join`; the `madrid_*` columns were gone by iOS 7 [confirmed: [Govan](https://personal.cis.strath.ac.uk/george.weir/cyfor14/papers/4_govan_ovans.pdf), [Forensic Focus](https://www.forensicfocus.com/articles/attributing-a-third-party-to-a-recovered-deleted-ios-sms-message/)]. **The exact iOS 6 schema is [unknown]** → spike P5-S1 | same [inferred] | same; SMServer reads it [confirmed] |
| Live incoming | Watch `sms.db`/`-wal` with kqueue in `mirrord` [inferred] | same | same, or in-process `__kIMChatMessageReceivedNotification` / `__kIMChatItemsDidChangeNotification` [confirmed: libsmserver] |
| Send | ChatKit `CKConversation sendMessage:` reportedly works **only inside MobileSMS** [confirmed: wiki note quoted in the SMServer guide]. SMS-only `CTMessageCenter sendSMSWithText:serviceCenter:toAddress:` worked on iOS 5 and, on 6/7, only from inside `imagent` [confirmed-weak: [SO](https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/19175209/sending-sms-using-ctmessagecenter-ios-7)]. IMCore from SpringBoard is **[unknown]** | IMCore from an app entitled with `com.apple.imagent`, `com.apple.imagent.chat`, `com.apple.private.imcore.imdpersistence.database-access`, `com.apple.private.ids.messaging`… [confirmed: Brooklyn `ent.plist`] | **Hook** `-[IMDaemonController _capabilities]` → `17159`, `connectToDaemon`, then `IMChatRegistry existingChatWithChatIdentifier:` / `chatForIMHandle:` + `IMMessage instantMessageWithText:flags:` + `IMChat sendMessage:`. Alternatively ChatKit `CKComposition` + `CKMediaObjectManager` for attachments (main thread) [confirmed: SMServer guide, libsmserver, Brooklyn] |
| Read/typing/tapbacks | n/a (tapbacks arrived later) | — | `markAllMessagesAsRead`, `setLocalUserIsTyping:`, `sendMessageAcknowledgment:` [confirmed: libsmserver] |

**What mirror does directly:**
- `mirrord` (root, no hooks) reads `sms.db` and contacts on **both** versions.
- The send path belongs in the SpringBoard agent (iOS 12). The agent is hook-free today (D-3/D-19).
  Before adding the `_capabilities` hook, try the hook-free variants: call
  `_setCapabilities:`/`setCapabilities:` directly, or give a small helper Brooklyn's entitlement set
  [inferred → P5-S2].
- iOS 6 can reuse D-25's per-app dylib inside MobileSMS, but MobileSMS has to be running
  [inferred → P5-S3].

---

## 2. Phone

| Need | iOS 6 | iOS 7–8 | iOS 12 |
|---|---|---|---|
| Incoming call + caller | CoreTelephony callbacks carry a `CTCallRef`; `CTCallCopyAddress` gives the number [confirmed: [SO](https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/22531941/disconnect-or-connect-an-iphone-call-programmatically)]. `CTTelephonyCenterAddObserver` + `kCTCallStatusChangeNotification` from `mirrord` [inferred] | 7: `TUTelephonyCall` (`[call call]` → `CTCallRef`). 8: `TUTelephonyCall` directly, in SpringBoard [confirmed: same SO] | Public **`CXCallObserver`** (cellular + CallKit VoIP; Apple DTS: it doesn't tell them apart) [confirmed: [Apple forum](https://developer.apple.com/forums/thread/849682)] |
| Dial | `CTCallDial(number)` worked on 6.1.4 with no entitlement [confirmed: [habr](https://habr.com/en/articles/233295/)] | Needs `com.apple.coretelephony.Calls.allow` (7.1.2, jailbroken) [confirmed: habr]. iOS 8.3 sandbox blocks it for apps [confirmed: [Apple DTS](https://developer.apple.com/forums/thread/3628)] | `CTCallDial` from a root process with `application-identifier = com.apple.coretelephony` [confirmed: [rpc-project telephony](https://rpc-project.readthedocs.io/en/latest/_modules/rpcclient/ios/telephony.html)]; `TUCallCenter dialWithRequest:` [inferred] |
| Answer / decline / end | `CTCallAnswer(ref)`, `CTCallDisconnect(ref)`, `CTCallListDisconnectAll()` [confirmed: SO, habr] | 8: `[TUTelephonyCall answer]` / `disconnect` in SpringBoard [confirmed: SO] | `CXCallController requestTransactionWithAction:` with `CXAnswerCallAction` / `CXEndCallAction` [confirmed: rpc-project]. `TUCallCenter answerCall:` / `disconnectCall:` exist in header dumps [confirmed: [SO](https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/35092182/getting-compile-errors-when-using-private-api-in-xcode)]; their behaviour is [unknown] |
| Hold / swap | `CTCallHold`/`Resume` [unknown] | TelephonyUtilities [unknown] | `CXSetHeldCallAction` [inferred] |
| History | `/private/var/wireless/Library/CallHistory/call_history.db`, table `call` (flags 4 = in, 5 = out, ~100-call cap) [confirmed: extract, [iPhone Wiki](https://www.theiphonewiki.com/wiki/Call_History_Database)]. No CallHistoryDB on the 4S (P5-recon) | 7: same. 8+: `CallHistory.storedata` [confirmed: extract, [O'Reilly](https://www.oreilly.com/library/view/practical-mobile-forensics/9781838647520/884428ff-4711-4a8b-934e-acfc249c7ec0.xhtml)] | `/var/mobile/Library/CallHistoryDB/CallHistory.storedata`, `ZCALLRECORD` (present, P5-recon) |

- **Existing tweaks are all on-device.** CallController (auto-answer, iOS 7/64-bit), HandsFree (wave
  to answer, 7.1+), CallSilent, CallBar/Auxo. None does remote control [confirmed: [search
  roundup](https://www.iclarified.com/37648/callcontroller-tweak-gets-updated-with-support-for-ios-7-64bit-devices),
  [AppAdvice](https://appadvice.com/appnn/2014/07/the-handsfree-jailbreak-tweak-lets-users-answer-calls-with-a-wave-of-their-hand)].
- **rpc-project** (GPL-3.0) is the only remote-ish implementation: Python driving native calls on
  modern iOS. Its exact functions are useful recipe material.
- **Mirror's path:**
  - iOS 6: everything from `mirrord` (C API, no entitlement needed on 6).
  - iOS 12: state through `CXCallObserver`, which can run in `mirrord` [inferred]. Actions from the
    SpringBoard agent, which already has telephony entitlements [inferred], or from `mirrord`
    signed with the coretelephony identity.
- Remotely answering connects the call **on the host**. Voice bridging is research/06.

---

## 3. Contacts, voicemail, calendar (feasibility only)

| Data | Store (root, read-only) | 6 | 7–8 | 12 | API alternative |
|---|---|---|---|---|---|
| Contacts | `/var/mobile/Library/AddressBook/AddressBook.sqlitedb` (`ABPerson` [confirmed: extract]; `ABMultiValue` for numbers/emails [inferred]) | ✅ measured | ✅ [inferred] | ✅ measured | `ABAddressBook` (all); Contacts.framework (9+). Brooklyn uses `com.apple.private.tcc.allow: kTCCServiceAddressBook` [confirmed] |
| Voicemail | `/var/mobile/Library/Voicemail/voicemail.db` + audio files [confirmed: extract, [O'Reilly](https://www.oreilly.com/library/view/practical-mobile-forensics/9781788839198/a5fda159-8920-48fb-b750-2ec2e6aa2b35.xhtml)] | ⚠️ | ⚠️ | ⚠️ | Visual voicemail only exists if the carrier offers it [inferred] |
| Calendar | `/var/mobile/Library/Calendar/Calendar.sqlitedb` [confirmed: extract] | ✅ | ✅ | ✅ | EventKit (public, 4+) [inferred] |

Read access is an S task on every version. Writes should go through the API only, never as raw
SQLite under a running daemon [inferred]. A root reader also sidesteps the iOS 6+ privacy prompts
[inferred].

---

## 4. Apple's own connectors (Continuity)

| Feature | Relay iPhone | Other device | Fit for this fleet |
|---|---|---|---|
| iPhone Cellular Calls | iOS **8.1+**, active carrier plan | iOS 8+ / OS X 10.10+, same network [confirmed: [Apple 102418](https://support.apple.com/102418)] | Only 5s (12.4.8) → iPad mini (8). The 4S (6) can't relay; the iPhone 5 (7) can't receive |
| Text Message Forwarding (SMS/MMS) | iOS 8.1+ | iOS 8+ [confirmed: same] | Same single pair. Needs iMessage on the same Apple ID [inferred] |
| Handoff | — | iOS 8+, iPhone 5+, iPad mini (all) [confirmed: same] | Resumes activities nearby. It is not a remote, so it is irrelevant |

- **Service risk:**
  - iOS 6 FaceTime died with a certificate expiry in April 2014 [confirmed:
    [MacRumors](https://www.macrumors.com/2014/04/24/ios-6-facetime-fix/)].
  - iCloud Backup was dropped for iOS ≤ 8 in Dec 2024 [confirmed:
    [MacRumors](https://www.macrumors.com/2024/12/19/icloud-backups-disabled-ios-8-or-earlier/)].
  - iCloud services stopped working on iOS 10 in Sept 2025 [confirmed:
    [MacRumors](https://www.macrumors.com/2025/09/15/apple-drops-icloud-support-ios-10-macos-sierra/)].
  - Whether iMessage/FaceTime still activate on iOS 8 in 2026 is **[unknown]**.
- **Verdict:** worth a one-hour spike (P5-S5) because it costs nothing. It is not a foundation: it
  needs the same Apple ID and the same LAN, and it doesn't cover the 4S.

---

## 5. Bluetooth profiles

| Profile (iPhone role) | Exposes | iOS on the host | Who can be the accessory |
|---|---|---|---|
| HFP (audio gateway) | Dial, answer, end, hold, caller ID, call audio | Old [inferred]. Apple's page lists HFP 1.8 for 5s+ [confirmed: [HT204387](https://support.apple.com/HT204387)] | Car kits. A Mac via `IOBluetoothHandsFreeDevice` (dial, accept, end, move audio to the Mac; SMS over AT doesn't work with iPhones) [confirmed: [Apple doc](https://developer.apple.com/documentation/iobluetooth/iobluetoothhandsfreedevice.md), [bt-dev](https://lists.apple.com/archives/bluetooth-dev/2013/Nov/msg00086.html) extract]. An iOS client has no HF API [inferred] |
| PBAP (server) | Contacts, call history | 1.2 on 5s+ (current page); older versions [unknown] | Car kits, BTstack |
| MAP (server) | Message notifications; current MAP 1.4 adds reply, compose, inbox, mark read | **iOS 6: classic Bluetooth only**; pushing a message on iOS 6 got "Service Unavailable" [confirmed: extracts, [bt-dev 2012](https://lists.apple.com/archives/bluetooth-dev/2012/Nov/msg00097.html), [2013](https://lists.apple.com/archives/bluetooth-dev/2013/Jul/msg00027.html)] | Car kits, Phone Link |
| ANCS (GATT) | All notifications, with IncomingCall/MissedCall/Voicemail categories | **iOS 7+** (spec v1.0, 2013-09-18). Positive/negative actions (accept/decline a call) **iOS 8+** (rev. 2014-09-17) [confirmed: [ANCS history](https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/RevisionHistory.html), [appendix](https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Appendix/Appendix.html)] | Watches, Macs (Notifyr: iOS 7, iPhone 4S+ [confirmed: [MacStories](https://www.macstories.net/news/notifyr-lets-you-receive-ios-notifications-on-your-mac/)]) |
| AMS (GATT) | Media commands and now-playing | iOS 8 [inferred from the 2014-09-17 spec] | BLE accessories |

- **The PC products confirm the limits.**
  - Microsoft Phone Link for iPhone: Bluetooth/BLE, iOS 14–15+, no group chats, no media, history
    only while connected [confirmed: [Macworld](https://www.macworld.com/article/1526760/microsoft-windows-imessage-phone-link-app.html),
    [MS support](https://support.microsoft.com/help/4531607)].
  - Intel Unison: discontinued 30 June 2025. Only messages sent or received while the app is active,
    no groups, no MMS [confirmed: [Intel](https://www.intel.com/content/www/us/en/support/articles/000094239/software/software-applications.html),
    [Tom's Hardware](https://www.tomshardware.com/software/intel-discontinues-unison-app-for-connecting-pcs-and-smartphones)].
  - Dell Mobile Connect: not researched.
- **BTstack** (installed on the 4S as 1.1-1):
  - The Cydia build runs its own daemon and switches Apple's stack off while it is active
    [confirmed: [btstack issues](https://code.google.com/archive/p/btstack/issues/224)].
  - It worked up to iOS 8.4 but not 9.1 [confirmed: [btstack-dev](https://groups.google.com/g/btstack-dev/c/_vGgS6RHsPA)].
  - Upstream BTstack lists HFP, PBAP, MAP and an ANCS client, but its licence is "free for
    non-commercial use" [confirmed: [repo](https://github.com/bluekitchen/btstack)], which is likely
    GPL-incompatible [inferred]. Which profiles the old iOS package has is [unknown].
- **Verdict: learn only.** The range is about 10 m, a client would lose its own Bluetooth, and the
  4S host has no ANCS.

---

## 6. Notification forwarding tweaks (beyond Pusher in 04)

| Tweak | iOS | Sends to | Licence |
|---|---|---|---|
| GrowlNotifier | 5+ | Growl (Mac/Windows) [confirmed: [iDB](https://www.idownloadblog.com/?p=127799)] | Closed [inferred] |
| pushNotify | 7 | Mac on the same Wi-Fi, can suppress on the phone [confirmed: [iMore](https://www.imore.com/pushnotify-sends-notifications-your-jailbroken-iphone-or-ipad-your-mac)] | Closed, paid |
| Notifyr (App Store) | 7+ | Mac over ANCS [confirmed: MacStories] | Closed |
| **Pusher** | **10–14** | Pushover, Pushbullet, IFTTT… | **No licence**, 2022 |
| **ForwardNotifier** | Sender 11–13, receiver 9–13 | PC over HTTPS. The old SSH mode allowed command execution on the receiver [confirmed: [repo](https://github.com/Greg0109/ForwardNotifier)] | **GPL-3.0** |

**Pusher's hooks by iOS version** [confirmed: Pusher `Tweak.xm`]:
- iOS 10–11: `-[BBServer publishBulletin:destinations:alwaysToLockScreen:]`
- iOS 12: `publishBulletin:destinations:`
- iOS 13–14: `publishBulletinRequest:destinations:`

The iOS 6 form is likely the 10–11 one [inferred]. All of these tweaks hook BBServer inside
SpringBoard. A hook-free `BBObserver` client from `mirrord` is **[unknown]** (P5-S6). Notifications
are the only generic route to Messenger 111 and Onegram on the 4S.

---

## 7. Summary: built in vs. existing

| Function | iOS 6: mirror built-in | iOS 12: mirror built-in | Existing tool that gives it "for free" |
|---|---|---|---|
| Message history + live | `mirrord` (SQLite) | `mirrord` (SQLite) | 12: SMServer12 CLI (GPL-3.0, scan first) |
| Send SMS/iMessage | agent (spike) | SB agent (IMCore) | 12: SMServer12 / WebMessage |
| Call state, dial, answer, end | `mirrord` (CoreTelephony C) | `mirrord` observer + SB agent actions | none |
| Call log, contacts | `mirrord` (SQLite) | `mirrord` (SQLite / Core Data store) | none |
| Notifications from any app | SB hook (new) | SB hook (new) | 12: Pusher (no licence), ForwardNotifier (sender 11–13) |
| Calls/SMS on another Apple device | — | Continuity to the iPad mini, if iOS 8 still activates | Continuity |

---

## 8. Open questions and spikes

- **P5-S1:** `sqlite3 sms.db .schema` (read-only) on the 4S and 5s; the same for
  `call_history.db`/`CallHistory.storedata`. Pass: tables and keys known for both.
- **P5-S2 (5s):** the agent sends an iMessage and an SMS to the owner's own number through IMCore,
  **without** a hook (`_setCapabilities:` or an entitled helper). Fallback: the one-line
  `_capabilities` hook.
- **P5-S3 (4S):** send on iOS 6: IMCore from SpringBoard vs. ChatKit in MobileSMS vs.
  `CTMessageCenter`.
- **P5-S4:** call control. 4S: `CTCallDial`/`Answer`/`Disconnect` from `mirrord`. 5s: `CXCallObserver`
  + `CXCallController`. **This needs a second phone and real calls, so ask the user first.**
- **P5-S5:** Continuity 5s → iPad mini (iOS 8): can iMessage and FaceTime still activate, and do
  calls and SMS relay?
- **P5-S6:** can a `BBObserver` client get bulletins without a hook, on 6 and 12?
- **For the user:**
  - May the SpringBoard agent carry narrow hooks (BBServer publish, IMDaemonController
    capabilities)? That would relax D-3.
  - Should message and notification content leave the host by default, or per host opt-in? Most
    of this content is sensitive (2FA codes).
- Housekeeping: plan.md used to point to `05-native-connectors-and-calls.md`. It now points here, and
  call audio and VoIP calls live in research/06.

## Sources

- SMServer: https://github.com/itsjunetime/smserver · https://raw.githubusercontent.com/itsjunetime/smserver/master/README.md · https://github.com/itsjunetime/smserver/blob/master/docs/IMCore_and_ChatKit.md · https://github.com/itsjunetime/smserver/issues/129 · https://github.com/itsjunetime/libsmserver (Tweak.xm) · https://github.com/jsupa/smserver
- WebMessage: https://www.idownloadblog.com/2021/01/29/webmessage/ · https://sgtaziz.github.io/repo/depiction/web/com.sgtaziz.webmessage.html · https://github.com/sgtaziz/WebMessage-Tweak · https://gh.r-mj.com/enzodjabali/iOSMB-Server
- Brooklyn / mautrix: https://docs.mau.fi/bridges/go/imessage/ios/setup.html · https://github.com/EthanRDoesMC/Brooklyn (rubicon/Tweak.xm, ent.plist) · https://github.com/mautrix/imessage
- Remote Messages / biteSMS: https://www.idownloadblog.com/2014/01/29/remote-messages-send-imessage-from-browser/ · https://www.idownloadblog.com/2016/08/29/windows-client-imessage/ · https://www.idevice.ro/en/2013/02/17/remote-messages-2-ios-6-iti-permite-sa-trimiti-imessagesms-uri-direct-de-pe-calculator-sau-o-tableta/ (403, extract) · https://www.idownloadblog.com/2014/02/18/review-bitesms-for-ios-7/ · https://forums.macrumors.com/threads/anyone-else-still-running-bitesms.1930803 · https://techcrunch.com/2018/12/15/cydia-shuts-down-purchasing-mechanism-for-its-jailbreak-app-store/amp/
- Mac bridges: https://docs.bluebubbles.app/server · https://www.github.com/airmessage/airmessage-server
- sms.db: https://personal.cis.strath.ac.uk/george.weir/cyfor14/papers/4_govan_ovans.pdf · https://www.forensicfocus.com/articles/attributing-a-third-party-to-a-recovered-deleted-ios-sms-message/
- Telephony: https://habr.com/en/articles/233295/ · https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/19175209/sending-sms-using-ctmessagecenter-ios-7 · https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/19101563/ios-7-private-api-to-disconnect-calls-ctcalldisconnect-does-not-work · https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/22531941/disconnect-or-connect-an-iphone-call-programmatically · https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/35092182/getting-compile-errors-when-using-private-api-in-xcode · https://developer.apple.com/forums/thread/3628 · https://rpc-project.readthedocs.io/en/latest/_modules/rpcclient/ios/telephony.html · https://developer.apple.com/forums/thread/849682 · https://developer.apple.com/documentation/callkit/cxcallobserver.md
- Call tweaks: https://www.iclarified.com/37648/callcontroller-tweak-gets-updated-with-support-for-ios-7-64bit-devices · https://appadvice.com/appnn/2014/07/the-handsfree-jailbreak-tweak-lets-users-answer-calls-with-a-wave-of-their-hand
- Stores: https://www.theiphonewiki.com/wiki/Call_History_Database · https://www.oreilly.com/library/view/practical-mobile-forensics/9781838647520/884428ff-4711-4a8b-934e-acfc249c7ec0.xhtml · https://www.oreilly.com/library/view/practical-mobile-forensics/9781788839198/a5fda159-8920-48fb-b750-2ec2e6aa2b35.xhtml
- Continuity / Apple services: https://support.apple.com/102418 · https://www.macrumors.com/2014/04/24/ios-6-facetime-fix/ · https://www.macrumors.com/2024/12/19/icloud-backups-disabled-ios-8-or-earlier/ · https://www.macrumors.com/2025/09/15/apple-drops-icloud-support-ios-10-macos-sierra/
- Bluetooth: https://support.apple.com/HT204387 · https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/RevisionHistory.html · https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Appendix/Appendix.html · https://developer.apple.com/library/ios/documentation/CoreBluetooth/Reference/AppleMediaService_Reference/Introduction/Introduction.html · https://lists.apple.com/archives/bluetooth-dev/2012/Nov/msg00097.html (502, extract) · https://lists.apple.com/archives/bluetooth-dev/2013/Jul/msg00027.html (502, extract) · https://developer.apple.com/documentation/iobluetooth/iobluetoothhandsfreedevice.md · https://lists.apple.com/archives/bluetooth-dev/2013/Nov/msg00086.html (extract)
- PC products: https://www.macworld.com/article/1526760/microsoft-windows-imessage-phone-link-app.html · https://support.microsoft.com/help/4531607 · https://www.intel.com/content/www/us/en/support/articles/000094239/software/software-applications.html · https://www.tomshardware.com/software/intel-discontinues-unison-app-for-connecting-pcs-and-smartphones · https://www.macstories.net/news/notifyr-lets-you-receive-ios-notifications-on-your-mac/
- BTstack: https://github.com/bluekitchen/btstack · https://code.google.com/archive/p/btstack/issues/224 · https://groups.google.com/g/btstack-dev/c/_vGgS6RHsPA
- Notifications: https://github.com/noahsaso/Pusher (Tweak.xm) · https://github.com/Greg0109/ForwardNotifier · https://www.idownloadblog.com/?p=127799 · https://www.imore.com/pushnotify-sends-notifications-your-jailbroken-iphone-or-ipad-your-mac

Every project above needs a security scan before any reuse (org policy). Licences: GPL-3.0 (SMServer,
ForwardNotifier, rpc-project) is compatible with mirror's GPL-3.0-or-later. AGPL-3.0 (Brooklyn,
mautrix) is better kept as reading material. Repos with no licence (libsmserver, WebMessage, Pusher,
SMServer12 fork) are all-rights-reserved: read them, don't copy them.
