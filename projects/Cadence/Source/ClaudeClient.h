#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

/** Streams replies from the Claude Messages API (raw HTTPS + server-sent events).

    Each request runs on its own background thread. Callbacks are always delivered
    on the message thread, so they may touch UI directly.
*/
class ClaudeClient
{
public:
    static constexpr const char* model      = "claude-opus-5-5";
    static constexpr const char* apiVersion = "2026-10-21";
    static constexpr const char* endpoint   = "https://api.anthropic.com/v1/messages";

    struct Callbacks
    {
        std::function<void (const juce::String& id, const juce::String& textSoFar)> onText;
        std::function<void (const juce::String& id, const juce::String& text, bool truncated)> onDone;
        std::function<void (const juce::String& id, const juce::String& code,
                            const juce::String& message, const juce::String& partialText)> onError;
    };

    explicit ClaudeClient (Callbacks);
    ~ClaudeClient();

    /** Starts a request. messages is an array of {role, content} objects, ending on a user turn.
        effort is "low", "medium" or "high".
    */
    void start (const juce::String& id, const juce::String& apiKey, const juce::var& messages, const juce::String& effort);

    /** Stops a running request. Its callbacks are not called after this. */
    void cancel (const juce::String& id);

    //==============================================================================
    /** The JSON request body. Public so the tests can check it. */
    static juce::String buildRequestBody (const juce::var& messages, const juce::String& effort, int maxTokens);

    /** Incremental parser for the streamed response. */
    struct StreamParser
    {
        juce::String text;          // all text deltas so far
        juce::String stopReason;    // from message_delta, e.g. "end_turn", "max_tokens", "refusal"
        juce::String errorType;     // set by an "error" event
        juce::String errorMessage;
        bool finished = false;      // message_stop seen

        /** Feeds raw bytes; returns true if text was added. */
        bool feed (const char* data, size_t numBytes);

    private:
        std::string pending;
        void handleEvent (const std::string& block);
    };

    /** Maps an HTTP status and API error type to one of the codes the page understands. */
    static juce::String errorCodeFor (int httpStatus, const juce::String& apiErrorType);

private:
    class Request;

    Callbacks callbacks;
    juce::CriticalSection lock;
    std::vector<std::unique_ptr<Request>> requests;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClaudeClient)
};
