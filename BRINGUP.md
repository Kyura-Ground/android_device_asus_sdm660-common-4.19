# ASUS SDM660 bring-up notes

The device, common, and kernel trees own the board configuration. Audio HAL,
display metadata, and telephony fixes must remain in their owning upstream
projects. Removing a manifest override or a patch file does not replace its fix.

## Audio configuration

Keep the TFA speaker at 16-bit PCM / 48 kHz. The speaker uses TERT_MI2S_RX;
the earpiece and wired headphones use INT0_MI2S_RX. The platform XML, mixer
defaults, and speaker policy must agree. Do not enable dynamic TFA slot widths
or advertise higher speaker formats without testing the firmware and clock path.

PCM VoIP uses the primary streams with `vendor.voice.path.for.pcm.voip=false`.
The dedicated `voip_tx` and `voip_rx` policy profiles stay removed. Keep the
compressed VoIP feature enabled: disabling that feature selects the separate
COPP VoIP path in this HAL. This is independent of music playback offload.

The HAL requests `echo-reference handset` for earpiece playback. Provide that
path on INT0_MI2S_RX so it cannot fall back to the TERT speaker reference. The
`echo-reference-voip` speaker path must also use TERT, with a separate handset
variant. The handset naming follows the same CAF behavior documented by
[raphael's handset echo reference fix][handset-reference]; its SLIM backend is
not applicable to ASUS.

The existing VoIP TX removal is adapted from
[LineageOS commit 6f33e604][voip-reference]. Neither that change nor the primary
VoIP configuration proves that WhatsApp capture works on a particular build.
Verify an actual voice/video call in earpiece, speaker, and wired headset modes,
including switching between them. Keep cellular calls and recording working.

Do not add a boot script disabling all playback offload or all Fluence to mask
a call routing problem. This HAL reads `ro.vendor.audio.sdk.fluencetype`, not
the older `ro.qc.sdk.audio.fluencetype` property.

## Remaining upstream requirements

The following findings were checked against the pinned source revisions below.
They remain unresolved by device/common/kernel configuration. Builds using only
the stock ROM projects still need the relevant upstream fixes.

| Owning project | Required behavior | Why device configuration cannot replace it |
| --- | --- | --- |
| Qualcomm audio HAL | Select the TERT speaker backend on ASUS SDM660 | `platform_init()` hardcodes INT4 mixer control names for SDM660. XML backend interface names do not change those control names. |
| Qualcomm audio HAL | Write channel maps using the control's element count | The noirq frontend exposes eight elements while `platform_set_channel_map()` submits its full 32-element array. |
| Qualcomm audio HAL | Write ordinary PCM channel maps after open and before prepare | The ordinary PCM driver stores the map in an open stream's runtime; a write before open returns `-EINVAL`. Realtime PCM has a separate persistent map. |
| Qualcomm display metadata | Clear the LINEAR_FORMAT value and validity on reset | The shared metadata implementation owns this state; a device property cannot correct a stale metadata entry. |
| Telephony | Gate ECNO criteria on AIDL network version 2 | Default criteria are created in the framework even without a carrier override. The legacy HIDL network interface does not support ECNO. |
| Telephony / legacy Keymaster compatibility | Handle the authenticated PIN key timeout rejected by Keymaster | This device logged `INSUFFICIENT_BUFFER_SPACE` for `AUTH_TIMEOUT=2147483647`. Preserve credential authentication; disabling SIM PIN storage is not an equivalent fix. |

Audio source: LineageOS `android_hardware_qcom_audio`,
`lineage-24.0-caf-sdm660`, revision
`f79ab9e5e2447f871d3fd8c307c878fa802fd6f1`.
Display source: LineageOS `android_vendor_qcom_opensource_display`,
`lineage-24.0`, revision `74a5c56b6229dbe518b43cf781e4c52e1a5ecb71`.
Telephony source: ProjectInfinity-X `frameworks_opt_telephony`, branch `17`,
revision `f09d5593d45a1565641e3d51f8456cd794aa7ec7`.

The deleted Soong memory patch affects the build host, not the phone. If the
builder still needs the same tuning, set Go's native `GOMEMLIMIT=40GiB` and
`GOGC=25` in the build environment instead of editing Soong. The memory limit is
soft; it is not a hard cap on total build RAM.
See the [Go garbage collector guide][go-gc] for these environment controls.

## Validation limits

Configuration checks and a harness exercising the upstream HAL's actual
`platform_set_echo_reference()` function verify the handset/speaker mapping,
route switching, and reset behavior. They do not verify microphone levels,
acoustic echo, DSP calibration, or a full ROM build. Runtime verification needs
the rebuilt ROM and a connected device. No kernel change is needed for the
echo-reference configuration fix.

[handset-reference]: https://github.com/hungphan2001/device_xiaomi_raphael/commit/795b5ca5a05480cb5cf7a824b42e811ecd5d6871
[voip-reference]: https://github.com/LineageOS/android_device_asus_sdm660-common/commit/6f33e60413e10f42c020d4d6739d0a3861bf3b82
[go-gc]: https://go.dev/doc/gc-guide
