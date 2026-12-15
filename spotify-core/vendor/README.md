# Patched librespot core

`librespot-core` 0.8.0 is vendored so Swiftify can work around
[librespot issue #1477](https://github.com/librespot-org/librespot/issues/1477).

Spotify currently rejects the native iOS AP handshake with `TryAnotherAP`. Spoofing only that
handshake lets the session connect but can leave subsequent authentication, HTTP, metadata, and
audio-key requests with a conflicting iOS identity, causing every track to fail loading.

The source change in `config.rs` gives iOS builds a consistent Linux protocol identity end-to-end.
This matches the working desktop/Keymaster OAuth path and does not change the iOS compilation
target or Core Audio output.

`spclient.rs` also gains `set_names_language`, an Accept-Language sent with every spclient
request, so names come in the language the user reads (Spotify gives Russian artists Latin
transliterations unless asked for Russian).

Remove the crates.io patch in `spotify-core/Cargo.toml` when upstream resolves the iOS issue and
lets names be asked for in a language another way.
