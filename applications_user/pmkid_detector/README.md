# PMKID / Deauth Detector

A passive 2.4 GHz Wi-Fi monitor for the T-Embed. It uses the board's own
radio in promiscuous mode and never transmits.

It watches for two things per access point:

- **PMKID** — the value carried in EAPOL message 1 of the WPA2 handshake.
  Capturing it is the first step of an offline `hashcat -m 22000` attack.
  The app shows the PMKID bytes and the BSSID; it does not crack anything.
- **Deauth / disassoc floods** — frames that kick clients off an AP, used
  to force a reconnection (and a fresh handshake) or as a denial of service.
  The app counts them per AP.

## Use

Apps > Misc > PMKID Deauth Detector. Pick **Monitor**; it hops channels
1–13 and lists APs live. Press **Back** to stop and see results, strongest
and most-attacked first. Select an AP for its BSSID, channel, counts and
PMKID hex.

Only assess networks you own or are authorised to test.
