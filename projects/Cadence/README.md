# Cadence

A lyrics writing plug-in (VST3 / AU / Standalone) in the Cicada look. It works
with Claude to:

- **Write** a full song from a brief (genre, mood, structure, point of view,
  rhyme, language).
- **Edit** the whole song or one section, leaving other lines word for word.
- **Extend** it with a verse, bridge, pre-chorus, outro or rap verse in the same
  meter and rhyme scheme.
- **Shorten** it to a radio edit, a third or half shorter, or a short clip.
- **Translate** it line for line, matching each line's syllable count so it
  still fits the melody, keeping the sentiment and, optionally, the rhyme scheme.
- **Write to a melody**: it finds the notes, key and tempo of a recording, then
  writes one syllable per note, with open vowels on high and held notes and
  phrase endings that are easy to sing.

The same page also runs as a claude.ai artifact; in the plug-in it gets a few
extras from the host:

| In the plug-in | |
| --- | --- |
| **Record track input** | Records the track's audio and MIDI (up to 3 minutes) and analyses it. With 4 or more MIDI notes the exact notes are used; otherwise the audio is pitch-tracked. The host tempo is used when it reports one. |
| **Choose an audio file** | A native file picker; WAV, AIFF, FLAC, OGG and MP3 everywhere, plus M4A on macOS and Windows. |
| **Play** | Plays the melody through the plug-in's output, mixed with the track. |
| **Saved with your project** | Lyric sheets and drafts are stored in the plug-in state, so they come back with the DAW session. |

Audio passes through untouched. In the standalone app the input is never sent to
the speakers.

## Claude API key

Cadence calls the Claude API (model `claude-opus-5-5`) with your own Anthropic
API key, and requests are billed to your Anthropic account. On first open it
asks for the key; you can change it any time with **API key** at the top right.
Create one in the Anthropic Console (console.anthropic.com).

The key is stored in plain text in Cadence's settings file:

| OS | File |
| --- | --- |
| Windows | `%APPDATA%\Cicada\Cadence.settings` |
| macOS | `~/Library/Application Support/Cicada/Cadence.settings` |
| Linux | `~/.config/Cicada/Cadence.settings` |

If no key is saved, Cadence uses the `ANTHROPIC_API_KEY` environment variable.
Only the prompt text and, for melodies, the list of notes are sent to Claude;
audio never leaves the computer.

## How it is built

The window is a JUCE `WebBrowserComponent` showing `Resources/cadence.html`, the
Cicada page, embedded with `juce_add_binary_data`. The page talks to C++ through
JUCE's native functions and events:

| Source | Does |
| --- | --- |
| `Source/ClaudeClient.*` | Streams replies from the Messages API over HTTPS (server-sent events) on background threads. Server-side refusal fallback is on. |
| `Source/PluginProcessor.*` | Records the input (audio and MIDI) lock-free, plays back the melody, saves the page's state. |
| `Source/PluginEditor.*` | The web view, the native functions the page calls, the API key setting, the file picker. |
| `Source/AudioTools.*` | Decoding, resampling to 16 kHz for analysis, MIDI note pairing. |

The page's source is `Web/cadence.html`. The plug-in embeds `Resources/cadence.html`,
a pure-ASCII copy made by `python3 Tools/embed_page.py`, because some web views
ignore the character set of a page the plug-in serves itself. Run the script after
editing the page.

## Build

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target Cadence_VST3 Cadence_Standalone
```

The JUCE checkout two levels up is used. On macOS add `Cadence_AU`.

- **Windows** needs the WebView2 SDK package (JUCE links its loader statically):
  `nuget install Microsoft.Web.WebView2 -Version 1.0.3485.44 -OutputDirectory C:\webview2`
  then configure with `-DJUCE_WEBVIEW2_PACKAGE_LOCATION=C:/webview2`. Users need
  the Edge WebView2 Runtime, which Windows 10 and 11 normally have.
- **Linux** needs `libwebkit2gtk-4.1-dev libgtk-3-dev libcurl4-openssl-dev
  libasound2-dev libfreetype-dev libfontconfig1-dev` (plus the usual JUCE X11
  packages). In the Linux standalone app, JUCE's yellow "input is muted" bar is
  covered by the web view's background; unmute the input in Options >
  Audio/MIDI Settings.

The `Cadence` GitHub Actions workflow builds the Windows and macOS packages on
every push that touches this folder, and publishes a release for a
`cadence-v<version>` tag.

## Tests

```
cmake -B build -DCADENCE_BUILD_TESTS=ON
cmake --build build --target CadenceTests
./build/CadenceTests_artefacts/Release/CadenceTests          # offline
./build/CadenceTests_artefacts/Release/CadenceTests --live   # also calls the API
```

The offline checks cover the request body, the streaming parser (split reads,
UTF-8, errors, refusals), error mapping, resampling, sample packing, decoding and
MIDI note pairing. `--live` sends one real request: with `ANTHROPIC_API_KEY` set
it expects a reply, otherwise it checks that a bad key is reported as such.

## Licence

Cadence is built with JUCE, which is licensed under AGPLv3 or a commercial JUCE
licence. Distributing Cadence as closed source, or selling it, needs a commercial
JUCE licence; see `LICENSE.md` at the repository root.
