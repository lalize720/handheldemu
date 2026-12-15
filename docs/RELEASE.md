# Releasing the app

For now the plan is to share the APK with friends; the Google Play steps are at the end for later.

## 1. Name, package id and version

All four are in `android/gradle.properties`:

```
appName=Mnemo Emu          # shown under the icon
appId=app.mnemoemu         # package id: updates must keep it; can never change on Play
versionCode=1              # whole number, must go up with every update you share
versionName=0.1.0          # what players see
```

After changing `appName`, run `python3 tools/store-art/make_svgs.py && node tools/store-art/render.js`
to redraw the store graphics in `docs/store/`.

The package id must be unique on Google Play and is usually a domain you own written
backwards (`com.yourname.emu`). Avoid other companies' trademarks in the name, icon and
package id (see "Store policy" below).

## 2. Make a signing key (once)

```
keytool -genkeypair -v -keystore ~/keys/mnemoemu-upload.jks -alias upload \
        -keyalg RSA -keysize 4096 -validity 10000
```

Keep the `.jks` file and its passwords safe and backed up, outside the repository.
Every update you share must be signed with this same key, so don't lose it. (If you
later publish on Google Play, this becomes your *upload* key.)

Then create `android/keystore.properties` (git ignores it):

```
storeFile=/home/you/keys/mnemoemu-upload.jks
storePassword=...
keyAlias=upload
keyPassword=...
```

On a build server, set `HANDHELDEMU_STOREFILE`, `HANDHELDEMU_STOREPASSWORD`,
`HANDHELDEMU_KEYALIAS` and `HANDHELDEMU_KEYPASSWORD` instead.

## 3. Build a signed APK to share

```
cd android && ./gradlew assembleRelease
```

The APK is `android/app/build/outputs/apk/release/MnemoEmu-0.1.0-release.apk`. In Android
Studio: Build > Generate Signed App Bundle / APK > APK, pick the keystore from step 2.
Without `keystore.properties` (or the Android Studio dialog) the release APK is
unsigned and won't install.

Send the APK file to friends (chat app, Drive, USB...). On their phone they open it
and allow "Install unknown apps" for the app they opened it from; Android may show a
Play Protect warning for apps from outside the store, which they can accept.

**Updates:** raise `versionCode` (and `versionName`) in `android/gradle.properties`,
build again with the *same* key, and send the new APK; it installs over the old one
and keeps saves. An APK signed with a different key (for example a debug build from
Android Studio's Run button) can't update it: the old one would have to be
uninstalled first, which deletes its saves.

**Your own phone:** debug builds you ran from Android Studio so far use the old
package id `dev.handheldemu`, so the release app installs as a separate app next to
it. Saves don't move over automatically, so keep playing in the old one until you
switch.

Before sharing, install the release APK and play a GB, a GBC and a GBA game for a few
minutes. The release build shrinks the Kotlin code (R8), so check that loading a game
works; if it crashes with `UnsatisfiedLinkError`, a keep rule is missing from
`android/app/proguard-rules.pro`.

What the release build does:
- Targets Android 16 (API 36); runs on Android 7.0 and newer.
- 16 KB page-aligned native library, for newer phones that use 16 KB memory pages.
- Code and resource shrinking.

## Later: Google Play

None of this is needed for sharing the APK.

Build an App Bundle instead: `./gradlew bundleRelease` →
`android/app/build/outputs/bundle/release/MnemoEmu-0.1.0-release.aab` (it includes native
debug symbols, so Play Console shows readable native crash reports).

### Play Console steps

1. Create a developer account (one-time fee) and the app, with the name above.
2. **Store listing**: text in `docs/store/listing.md`; icon `docs/store/icon-512.png`;
   feature graphic `docs/store/feature-graphic.png`; 2-8 phone screenshots (take them
   with homebrew or your own games' title screens; see the policy notes).
3. **Privacy policy**: host `docs/PRIVACY.md` somewhere public (for example a GitHub
   Pages site or a public gist) and paste the link.
4. **Data safety**: no data collected, no data shared (the app has no servers;
   the Wi-Fi link sends a game straight to the other phone on the same network).
5. **Content rating** questionnaire: a utility/emulator with no content of its own.
6. **Target audience**: 13+ is simplest (no ads, no accounts).
7. **Testing**: upload the `.aab` to Internal testing first. New personal developer
   accounts must run a closed test with at least 12 testers for 14 days before they
   can publish to production.

### Store policy notes for emulators

Google Play allows emulators, but apps are removed for:
- Including or linking to commercial games or BIOS files. This app ships none and
  only opens files the player chooses.
- Using a console maker's trademarks or artwork: their logos, console pictures, or
  their names in the app name or icon. In the description, describing which files the
  app opens is the usual practice, but stay factual and say the app isn't affiliated.
- Screenshots showing commercial games. Use homebrew or public-domain test programs.
