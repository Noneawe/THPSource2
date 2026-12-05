# Android

A build of the Linux port for Android 9+ (OpenGL ES 3.1), `arm64-v8a` and `x86_64`. The built tree holds no game data (see step 4 about the icon).

## Build
1. Unpack SDL 3.4.2's source to `.tools/android/SDL3-3.4.2/` (SDL3-3.4.2.tar.gz, SHA-256
   `ef39a2e3f9a8a78296c40da701967dd1b0d0d6e267e483863ce70f8a03b4050c`).
2. `android/build-ffmpeg.sh <ffmpeg-8.0 source>` (the Bink demuxer and decoders only, LGPL).
3. Write `android/local.properties`: `sdk.dir=/path/to/Android/Sdk` (NDK 27.2, CMake 3.22.1).
4. Optional: the app has its own icon (a skateboard). `android/make-icon.py <THawk2.exe>` (7-Zip, Pillow) makes one from your own copy instead. An APK with it
   holds art from the game: keep it to yourself.
5. `android/build.sh` (JDK 17, Gradle 8.13 from the wrapper cache; set `JAVA_HOME` / `GRADLE` otherwise).

The APK is `android/app/build/outputs/apk/release/app-release.apk`, signed with the debug key (for testing).

## Play
Copy a data folder made from your own copy of the game ([how to make it](../r36s/DATA.md)) to the device.
On the first start press "Pick data folder" and choose it; it is copied into the app. Android does not let the picker take the Download folder itself: use a folder inside it.

- The picture fills the screen's shape: 3D levels show more to the sides, menus and movies stay 4:3.
- The pad drawn on the screen is laid out as an Xbox pad, with two analog sticks: the left one is movement (the game reads no D-pad besides it), the right one turns the camera (an empty `OT_FREELOOK=` in `env.txt` turns that off). It hides while a real pad is connected.
- Levels run at 60 fps with the fog off. `env.txt` can undo it: `OT_FRAME_RATE=30`, `OT_FOG_DISTANCE=100`.
- The stick also reaches the game's analog code, which the PC version leaves idle (`OT_PAD_ANALOG=1`, set by the app; empty in `env.txt` turns it off). Pushed between about a third and a half it turns gently, further it turns as the PC version does. Balance and braking see the stick too.
- Start pauses, Back (Select) moves the camera.
- Every pad plays player 1: there is no two-pad split screen on Android.

`env.txt` in the app's files directory (`Android/data/org.opentony.app/files/`) may hold `KEY=VALUE` lines, the
settings of the other builds (for example `OT_INTERNAL_RESOLUTION=480`). The log is `log.txt` beside it.

## Emulator
The port needs OpenGL ES 3.1, which the emulator's default translator does not give. An Android 35 image with
`-feature GLESDynamicVersion,GuestAngle` does. With the same flags an Android 37 image showed the app's windows black.
