# Forwarding calls (Messenger & co., and cellular) to the client — research

> Date: 2026-11-24 · Question (user): "It would be interesting to know if we can forward a call from
> an app like Messenger or others." · Inputs: a research agent's findings (web, Nov 2026) and the
> lab recon in [spikes/P5-recon.md](../spikes/P5-recon.md). Tags as in research/04:
> **[confirmed: source]**, **[inferred]**, **[unknown]**. The agent's draft file was lost; this
> write-up keeps its sourced findings, and the audio section (§4) is a feasibility assessment only.

## TL;DR

- **A Messenger / WhatsApp / Viber / Skype call can't be forwarded on this fleet, because the
  official apps don't run on these iOS versions any more:**
  - Messenger and WhatsApp need **iOS 15.1+** (WhatsApp 15.5+ from 30 Nov 2026; it dropped
    iOS 12 in May 2025).
  - Viber needs **iOS 16.4+** and Telegram **iOS 15.0+**.
  - Skype **shut down on 5 May 2025**.

  [confirmed: App Store listings, WhatsApp FAQ, Microsoft support; collected by the agent]
- **The 4S's legacy clients are long shots:**
  - Messenger 111.0 (plist-patched) is a 2017 build. Messenger 1:1 calls are end-to-end
    encrypted by default since Dec 2023 [confirmed: Meta announcement], so an old build very
    likely can't join them **[inferred]**.
  - Onegram (community Telegram client) has no public documentation; call support is
    **[unknown]**.
  - A 10-minute manual test settles it: does each app log in, does it have a call button, and does
    a call to a consenting account connect?
- **FaceTime:**
  - Dead on iOS 6 since 16 Apr 2014 (a certificate expired; the fix needed iOS 7.0.4+)
    [confirmed: MacRumors].
  - Works on the 5s today. But the certificate that keeps FaceTime/iMessage/activation working
    past **January 2027** shipped only in **iOS 12.5.8** [confirmed: 9to5Mac], so on 12.4.8
    expect them to stop around then **[inferred]**. The 5s rule "never install the 12.5.8
    update" (it would remove the checkra1n jailbreak until re-jailbroken) now has a cost.
- **What's realistic is cellular calls, if a host has a SIM:**
  1. **Remote call control without audio.** The client rings and shows the caller, with
     Answer / Decline / End / Speaker. The voice stays on the host (speakerphone).
  2. **Carrier forwarding toggle.**
  3. **Continuity "Calls on Other Devices"** for the single 5s → iPad mini pair.
- **Two-way audio relay** (talk through the client) would mean hooking the host's system audio
  path: an L-size project with high risk and consent issues (§4). It isn't recommended for
  Phase 5.

## 1. Reality check: do the VoIP apps still run?

| App | Current minimum iOS | iOS 6 | iOS 7/8 | iOS 12 | Source |
|---|---|---|---|---|---|
| Messenger | 15.1 (v588.0.0) | ❌ (patched v111 on the 4S: calls likely ❌ **[inferred]**) | ❌ | ❌ | App Store; Meta E2EE announcement (Dec 2023) |
| WhatsApp | 15.1, 15.5 from 30 Nov 2026 | ❌ | ❌ | ❌ (dropped May 2025) | WhatsApp FAQ |
| Viber | 16.4 (v29.6.0) | ❌ | ❌ | ❌ | App Store |
| Telegram | 15.0 (v13.3) | Onegram legacy client: **[unknown]** | ❌ | ❌ | App Store |
| Skype | shut down 5 May 2025 | ❌ | ❌ | ❌ | Microsoft support |
| FaceTime | — | ❌ since Apr 2014 | ✅ 7.0.4+ | ✅ until ~Jan 2027 on 12.4.8 | MacRumors; 9to5Mac |

For these apps the honest route is the official one: a modern device logged into the same
account (WhatsApp allows up to 4 linked devices). Mirror isn't involved.

## 2. Call control from the client (cellular; VoIP where a call UI exists)

| | iOS 6 | iOS 7–9 | iOS 10–12 |
|---|---|---|---|
| State (ringing, caller, active) | CoreTelephony notifications from `mirrord` | same + TelephonyUtilities | public `CXCallObserver` (sees every call, VoIP via CallKit too) |
| Answer / end / dial | `CTCallAnswer`, `CTCallDisconnect`, `CTCallDial`: no entitlement needed [confirmed per agent: Habr, Stack Overflow mirror] | same calls need `com.apple.coretelephony.Calls.allow` [confirmed per agent] | `CXCallController` actions; rpc-project (GPL-3.0) does it signed as `com.apple.coretelephony` [confirmed per agent] |
| Fallback | tap injection on the host's call screen (works today) | same | same |

Effort S–M. It fits the existing agent and daemon (research/05 §2 has the API details). The
client shows an incoming-call card; Answer puts the host on speaker. Useful when the host phone
sits next to someone, or to decline or end calls remotely. Not a phone in your pocket.

## 3. Alternatives without audio work

| Option | What you get | iOS | Effort | Notes |
|---|---|---|---|---|
| Carrier forwarding (GSM `**21*<n>#` always, `**61*<n>#` no answer) | Calls ring on another **phone number** | any | S | Needs the destination to have its own line; the daemon can dial the MMI codes. **[confirmed per agent]** |
| Continuity "Calls on Other Devices" | The iPad mini rings and you talk on it (cellular calls of the 5s) | relaying iPhone 8.1+, other device 8+ | none (settings) | Only the 5s → iPad mini pair qualifies; same Apple ID for iCloud + FaceTime, same Wi-Fi [confirmed: Apple support]. Whether Apple ID services still activate on iOS 8 in 2026 **[unknown]** |
| Same account on a modern device | Messenger/WhatsApp calls | 15+ | none | Outside mirror |
| Bluetooth HFP via BTstack (client as headset) | Call audio on the client, ~10 m | 4S has BTstack | M–L | Licence forbids commercial use (BlueKitchen LICENSE clause 4), not GPL-compatible; iOS port no longer in its README; whether iPhone hardware gives SCO audio to BTstack **[unknown]**. **Not recommended.** |
| ANCS | Notification + accept/decline over BLE | 7+ (actions 8+) | M | The 4S host has none; redundant once a root daemon is on the LAN. **Not recommended.** |

## 4. Two-way audio relay: feasibility only

The goal would be to hear the call on the client and talk through the client's microphone:
"forward the call" over the LAN.
- **Where the audio is.** Cellular call audio and VoIP audio are mixed and routed by system audio
  services (`mediaserverd` on iOS 6; the audio daemons on iOS 12), or inside the VoIP app's own
  audio unit **[inferred]**. No public API exposes either direction.
- **Existence proof.** Jailbreak call-recorder tweaks (e.g. limneos' Call Recorder) capture the
  downlink and uplink of calls on iOS 6–12, so capture is possible with code injected into the
  audio path **[inferred: its site blocked fetching]**. No tweak was found that *replaces* the
  uplink (a "virtual microphone" for calls) **[unknown]**.
- **What mirror would add:** a low-latency audio stream both ways over the existing TLS session,
  plus echo cancellation on the client (VoiceProcessingIO), codecs available on iOS 6 (PCM, or
  AAC-ELD/iLBC via AudioConverter **[inferred]**), and jitter buffering.
- **Cost and risk.** Hooks in a system audio daemon (a crash drops every call, and the daemon
  differs per iOS version), uplink injection unproven, echo and latency work, and two OS versions
  to support. Effort **L**, risk high, with no reusable licensed code.
- **Consent.** Relaying isn't recording, but a third person hears the call. Canada (Criminal Code
  s.184(2)(a)) allows one-party consent; some places (e.g. California Penal Code 632/632.7)
  require all parties to consent to recording. If built at all: host opt-in, a visible
  indicator, never record.

Verdict: not for Phase 5. Revisit only if cellular call control (§2) proves too limited **and** a
host with a SIM is used this way in practice.

## 5. Recommendation

1. **Cellular call control without audio** (§2), shipped together with research/05's Phone work.
   Only worth it if a host has an active SIM.
2. **Carrier forwarding toggle** in the host settings (S), same condition.
3. **Continuity test** 5s → iPad mini (no code).
4. **Messenger and friends:** a manual 10-minute test of the 4S's Messenger 111 and Onegram
   (login, call button, a call to a consenting account). Build nothing until one actually
   connects.
5. No audio relay, no Bluetooth HFP.

## 6. Open questions for the user
- Does either host phone have an **active SIM**? (decides whether §2/§3 are worth anything)
- Is the real goal **cellular calls**, or specifically **Messenger** calls?
- Is updating the 5s to **12.5.8** acceptable later (keeps iMessage/FaceTime past Jan 2027,
  removes the jailbreak until checkra1n is run again)?

## Sources
"(extract)" = only a search-engine extract was seen (not fetched, or fetching was blocked).

- [Messenger, App Store (iOS 15.1+)](https://apps.apple.com/us/app/messenger/id454638411)
- [WhatsApp supported OS FAQ (15.1; 15.5 from 30 Nov 2026)](https://faq.whatsapp.com/en/general/26000006)
- [9to5Mac: WhatsApp iOS 15.5 cut-off](https://9to5mac.com/2026/06/10/whatsapp-to-drop-support-for-these-older-ios-and-ipados-versions-later-this-year/)
- [WABetaInfo: WhatsApp drops iOS 12, May 2025](https://wabetainfo.com/whatsapp-to-drop-support-for-older-ios-versions-and-iphone-models-starting-may-2025/) (extract)
- [Viber, App Store (iOS 16.4+)](https://apps.apple.com/us/app/-/id382617920)
- [Telegram, App Store (iOS 15.0+)](https://apps.apple.com/app/-/id686449807)
- [MacRumors: Telegram voice calls, 2017](https://www.macrumors.com/2017/03/30/telegram-messaging-encrypted-voice-calling/) (extract)
- [Microsoft: Skype retiring May 2025](https://support.microsoft.com/en-us/skype/skype-is-retiring-in-may-2025-what-you-need-to-know-2a7d2501-427f-485e-8be0-2068a9f90472) (extract)
- [Meta: default E2EE on Messenger, Dec 2023](https://about.fb.com/news/2023/12/default-end-to-end-encryption-on-messenger/) (extract)
- [MacRumors forums: patched Messenger on iOS 6](https://forums.macrumors.com/threads/fb-messenger-works-again-on-ios-6.2089352) (extract, 403)
- [WhatsApp multi-device architecture](https://engineering.fb.com/2021/07/14/security/whatsapp-multi-device/) (extract)
- [MacRumors: iOS 6 FaceTime certificate expiry, 2014](https://www.macrumors.com/2014/04/24/ios-6-facetime-fix/)
- [9to5Mac: iOS 12.5.8 extends iMessage/FaceTime](https://9to5mac.com/2026/01/26/apple-updates-ios-12-to-extend-imessage-and-facetime-support-on-older-devices/)
- [TechRadar: Jan 2026 certificate renewals](https://www.techradar.com/pro/apple-just-patched-some-versions-of-ios-that-are-over-a-decade-old-so-it-might-want-to-hold-on-to-that-good-old-iphone-for-a-bit)
- [Apple: Calls on Other Devices](https://support.apple.com/en-us/HT209456) (extract)
- [Habr: CoreTelephony calls and entitlements](https://habr.com/en/articles/233295/)
- [SO mirror: Calls.allow entitlement on iOS 7](https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/19101563/ios-7-private-api-to-disconnect-calls-ctcalldisconnect-does-not-work)
- [SO mirror: CTCallAnswer on iOS 6](https://kiwix.lema.org/stackoverflow.com_en_all_2023-11/questions/14340497/ios-private-api-accept-incoming-phone-call) (extract, 401)
- [SO mirror: TUCallCenter on iOS 7](https://kaweah.freedombox.rocks/kiwix/content/stackoverflow.com_en_all_2023-11/questions/18955156/ios-7-alternative-to-ctcall)
- [rpc-project telephony module (CallKit actions, GPL-3.0)](https://rpc-project.readthedocs.io/en/latest/_modules/rpcclient/ios/telephony.html)
- [Apple: CXCallObserver](https://developer.apple.com/documentation/callkit/cxcallobserver) · [CXCallController](https://developer.apple.com/documentation/callkit/cxcallcontroller) · [forums: observer scope](https://developer.apple.com/forums/thread/674625) (extract)
- [MacStories: WhatsApp CallKit, 2016](https://www.macstories.net/ios/whatsapp-adds-siri-and-callkit-integration-for-ios-10/) (extract) · [MacRumors: Messenger CallKit, 2016](https://www.macrumors.com/2016/09/22/facebook-messenger-callkit-support-update/amp) (extract)
- [CallBar XS (iOS 12 VoIP call UI tweak)](https://ioshacker.com/cydia/callbar-xs-ios-12-redesigns-call-interface)
- [Apple ANCS specification appendix](https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Appendix/Appendix.html) (extract)
- [BTstack README](https://raw.githubusercontent.com/bluekitchen/btstack/master/README.md) · [BTstack LICENSE (non-commercial)](https://raw.githubusercontent.com/bluekitchen/btstack/master/LICENSE) · [licensing discussion](https://groups.google.com/g/btstack-dev/c/nLZzs7tPUhI) (extract)
- [Call forwarding (GSM codes)](https://en.wikipedia.org/wiki/Call_forwarding) (extract) · [ETSI TS 124 082](https://www.etsi.org/deliver/etsi_TS/124000_124099/124082/03.00.00_60/ts_124082v030000p.pdf) (extract)
- [Criminal Code of Canada s.184](https://laws.justice.gc.ca/eng/acts/c-46/section-184.html) (extract) · [California Penal Code 632](https://law.justia.com/codes/california/code-pen/part-1/title-15/chapter-1-5/section-632) (extract) · [RCFP California guide](https://www.rcfp.org/reporters-recording-guide/california/) (extract)
- Not fetched (blocked): stackoverflow.com, help.viber.com, forums.macrumors.com, limneos.net,
  developer.limneos.net. The call-recorder claim in §4 is therefore **[inferred]**.
