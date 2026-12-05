#!/bin/sh
# builds app/build/outputs/apk/release/app-release.apk (README.md)
cd "$(dirname "$0")" || exit 1
export JAVA_HOME=${JAVA_HOME:-/usr/lib/jvm/java-17-openjdk-amd64}
GRADLE=${GRADLE:-$(ls -d "$HOME"/.gradle/wrapper/dists/gradle-8.13-bin/*/gradle-8.13/bin/gradle)}
exec "$GRADLE" --offline -q assembleRelease "$@"
