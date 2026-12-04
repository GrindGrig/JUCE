// Checks for Cadence's native helpers, without a plug-in host.
//
//   cmake -B build -DCADENCE_BUILD_TESTS=ON && cmake --build build --target CadenceTests
//   ./build/CadenceTests_artefacts/<config>/CadenceTests          offline checks only
//   ./build/CadenceTests_artefacts/<config>/CadenceTests --live   also calls the Claude API:
//       with ANTHROPIC_API_KEY set it streams a short reply; without it, it checks that a
//       bad key comes back as the "auth" error.

#include "ClaudeClient.h"
#include "AudioTools.h"

using namespace juce;

namespace
{
    int failures = 0;

    void check (bool condition, const String& what)
    {
        std::cout << (condition ? "  ok    " : "  FAIL  ") << what << std::endl;
        if (! condition)
            ++failures;
    }

    void testRequestBody()
    {
        std::cout << "Request body" << std::endl;
        auto* msg = new DynamicObject();
        msg->setProperty ("role", "user");
        msg->setProperty ("content", "Write a chorus");
        const auto body = JSON::parse (ClaudeClient::buildRequestBody (Array<var> { var (msg) }, "medium", 32000));

        check (body["model"].toString() == "claude-opus-5-5", "uses claude-opus-5-5");
        check ((bool) body["stream"], "streams");
        check ((int) body["max_tokens"] == 32000, "max_tokens");
        check (body["output_config"]["effort"].toString() == "medium", "effort in output_config");
        check (body["fallbacks"].toString() == "default", "server-side fallback on");
        check (body["thinking"].isVoid(), "no thinking override (adaptive by default)");
        check (body["messages"][0]["content"].toString() == "Write a chorus", "messages passed through");
    }

    void testStreamParser()
    {
        std::cout << "Stream parser" << std::endl;
        const std::string stream =
            "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\"}}\n\n"
            "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
            "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"\"}}\n\n"
            "event: ping\ndata: {\"type\":\"ping\"}\n\n"
            "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"[Chorus]\\nSo I dr\"}}\n\n"
            "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"ive \\u00e9t\\u00e9\"}}\n\n"
            "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":{\"output_tokens\":12}}\n\n"
            "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";

        // Feed it in awkward 7-byte pieces, as a network read might deliver it.
        ClaudeClient::StreamParser parser;
        for (size_t i = 0; i < stream.size(); i += 7)
            parser.feed (stream.data() + i, std::min ((size_t) 7, stream.size() - i));

        check (parser.text == String::fromUTF8 ("[Chorus]\nSo I drive été"), "joins text deltas across split reads, keeps UTF-8");
        check (parser.stopReason == "end_turn", "stop reason");
        check (parser.finished, "message_stop seen");

        ClaudeClient::StreamParser crlf;
        const std::string crlfStream = "event: content_block_delta\r\ndata: {\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi\"}}\r\n\r\n";
        crlf.feed (crlfStream.data(), crlfStream.size());
        check (crlf.text == "Hi", "CRLF line endings");

        ClaudeClient::StreamParser error;
        const std::string errorStream = "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}\n\n";
        error.feed (errorStream.data(), errorStream.size());
        check (error.errorType == "overloaded_error" && error.errorMessage == "Overloaded", "error event");

        ClaudeClient::StreamParser refusal;
        const std::string refusalStream = "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"refusal\"}}\n\n";
        refusal.feed (refusalStream.data(), refusalStream.size());
        check (refusal.stopReason == "refusal", "refusal stop reason");
    }

    void testErrorCodes()
    {
        std::cout << "Error codes" << std::endl;
        check (ClaudeClient::errorCodeFor (401, "authentication_error") == "auth", "401 -> auth");
        check (ClaudeClient::errorCodeFor (429, {}) == "rate_limited", "429 -> rate_limited");
        check (ClaudeClient::errorCodeFor (529, "overloaded_error") == "upstream_error", "529 -> upstream_error");
        check (ClaudeClient::errorCodeFor (400, "invalid_request_error") == "invalid_request", "400 -> invalid_request");
        check (ClaudeClient::errorCodeFor (0, {}) == "network", "no connection -> network");
    }

    void testResample()
    {
        std::cout << "Resampling" << std::endl;
        const double inRate = 48000.0, freq = 440.0;
        std::vector<float> sine (48000);
        for (size_t i = 0; i < sine.size(); ++i)
            sine[i] = 0.5f * std::sin (MathConstants<float>::twoPi * (float) freq * (float) i / (float) inRate);

        const auto out = AudioTools::resample (sine.data(), (int) sine.size(), inRate, AudioTools::analysisRate);
        check (std::abs ((int) out.size() - 16000) <= 1, "48 kHz -> 16 kHz length");

        // Count rising zero crossings to check the pitch survived.
        int crossings = 0;
        for (size_t i = 1001; i < out.size(); ++i)
            if (out[i - 1] < 0 && out[i] >= 0)
                ++crossings;
        const auto measured = crossings / ((double) (out.size() - 1001) / AudioTools::analysisRate);
        check (std::abs (measured - freq) < 3.0, "440 Hz stays 440 Hz (measured " + String (measured, 1) + ")");

        std::vector<float> high (48000);
        for (size_t i = 0; i < high.size(); ++i)
            high[i] = 0.5f * std::sin (MathConstants<float>::twoPi * 12000.0f * (float) i / (float) inRate);
        const auto aliased = AudioTools::resample (high.data(), (int) high.size(), inRate, AudioTools::analysisRate);
        float peak = 0;
        for (size_t i = 1000; i < aliased.size(); ++i)
            peak = jmax (peak, std::abs (aliased[i]));
        check (peak < 0.05f, "12 kHz is filtered out before going to 16 kHz (peak " + String (peak, 3) + ")");
    }

    void testBase64()
    {
        std::cout << "Sample packing" << std::endl;
        const std::vector<float> samples { 0.0f, 1.0f, -0.5f };
        MemoryOutputStream decoded;
        Base64::convertFromBase64 (decoded, AudioTools::floatsToBase64 (samples));
        check (decoded.getDataSize() == 12, "4 bytes per sample");
        const auto* f = static_cast<const float*> (decoded.getData());
        check (exactlyEqual (f[0], 0.0f) && exactlyEqual (f[1], 1.0f) && exactlyEqual (f[2], -0.5f), "round trip");
    }

    void testDecode()
    {
        std::cout << "Decoding a file" << std::endl;
        const auto file = File::createTempFile (".wav");
        {
            WavAudioFormat wav;
            std::unique_ptr<OutputStream> out = std::make_unique<FileOutputStream> (file);
            auto writer = wav.createWriterFor (out, AudioFormatWriterOptions{}.withSampleRate (44100.0)
                                                                              .withNumChannels (2)
                                                                              .withBitsPerSample (16));
            AudioBuffer<float> buffer (2, 44100);
            for (int i = 0; i < 44100; ++i)
            {
                buffer.setSample (0, i, 0.5f);   // left
                buffer.setSample (1, i, -0.1f);  // right
            }
            writer->writeFromAudioSampleBuffer (buffer, 0, 44100);
        }

        const auto decoded = AudioTools::decodeFile (file);
        check (decoded.mono.size() == 44100 && std::abs (decoded.fullDuration - 1.0) < 1e-6, "one second at 44.1 kHz");
        check (std::abs (decoded.mono[1000] - 0.2f) < 0.001f, "stereo mixed to mono");
        file.deleteFile();
    }

    void testMidiNotes()
    {
        std::cout << "MIDI notes" << std::endl;
        const double sr = 48000;
        const std::vector<AudioTools::MidiEvent> events {
            { 0,     60, true  }, { 24000, 60, false },   // C4 for 0.5 s
            { 24000, 64, true  },                         // E4 ...
            { 36000, 67, true  },                         // ... cut off by G4 (legato overlap)
            { 40000, 64, false },                         // late note-off for E4: ignored
            { 60000, 67, false },
            { 72000, 72, true  }                          // C5, still held when recording stops
        };
        const auto notes = AudioTools::notesFromMidi (events, sr, 2.0);

        check (notes.size() == 4, "four notes");
        check ((int) notes[0]["midi"] == 60 && std::abs ((double) notes[0]["t1"] - 0.5) < 1e-9, "first note and its end");
        check ((int) notes[1]["midi"] == 64 && std::abs ((double) notes[1]["t1"] - 0.75) < 1e-9, "overlap ends the older note");
        check ((int) notes[3]["midi"] == 72 && std::abs ((double) notes[3]["t1"] - 2.0) < 1e-9, "held note ends with the recording");
    }

    /** Runs one real request through ClaudeClient and the message loop, as the plug-in does. */
    void testLiveRequest()
    {
        std::cout << "Live Claude API request" << std::endl;
        const auto realKey = SystemStats::getEnvironmentVariable ("ANTHROPIC_API_KEY", {});
        const auto key = realKey.isNotEmpty() ? realKey : String ("sk-ant-not-a-real-key");

        String outcome, code, text, message;
        int textEvents = 0;

        struct Timeout final : Timer
        {
            void timerCallback() override { MessageManager::getInstance()->stopDispatchLoop(); }
        } timeout;

        const auto finish = [] { MessageManager::getInstance()->stopDispatchLoop(); };

        ClaudeClient client ({
            [&] (const String&, const String&) { ++textEvents; },
            [&] (const String&, const String& t, bool) { outcome = "done"; text = t; finish(); },
            [&] (const String&, const String& c, const String& m, const String&) { outcome = "error"; code = c; message = m; finish(); }
        });

        auto* msg = new DynamicObject();
        msg->setProperty ("role", "user");
        msg->setProperty ("content", "Write one short line of song lyrics about rain. Reply with the line only.");
        client.start ("live", key, Array<var> { var (msg) }, "low");

        timeout.startTimer (120000);
        MessageManager::getInstance()->runDispatchLoop();
        timeout.stopTimer();

        const auto what = outcome.isEmpty() ? String ("timed out") : outcome + " " + code + " " + message;

        if (realKey.isNotEmpty())
        {
            check (outcome == "done", "reply received (" + what.trim() + ")");
            check (text.trim().isNotEmpty(), "reply text: " + text.trim().quoted());
            std::cout << "        streamed updates: " << textEvents << std::endl;
        }
        else
        {
            check (outcome == "error" && code == "auth", "a bad key comes back as auth (" + what.trim() + ")");
        }
    }
}

int main (int argc, char* argv[])
{
    MessageManager::getInstance();

    testRequestBody();
    testStreamParser();
    testErrorCodes();
    testResample();
    testBase64();
    testDecode();
    testMidiNotes();

    if (argc > 1 && String (argv[1]) == "--live")
        testLiveRequest();

    MessageManager::deleteInstance();

    std::cout << (failures == 0 ? "All tests passed" : String (failures) + " test(s) failed") << std::endl;
    return failures == 0 ? 0 : 1;
}
