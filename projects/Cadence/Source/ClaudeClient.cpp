#include "ClaudeClient.h"

using namespace juce;

//==============================================================================
String ClaudeClient::buildRequestBody (const var& messages, const String& effort, int maxTokens)
{
    auto* body = new DynamicObject();
    body->setProperty ("model", model);
    body->setProperty ("max_tokens", maxTokens);
    body->setProperty ("stream", true);

    auto* outputConfig = new DynamicObject();
    outputConfig->setProperty ("effort", effort);
    body->setProperty ("output_config", var (outputConfig));

    // If a safety classifier declines, the API re-runs the request on a fallback model it picks.
    body->setProperty ("fallbacks", "default");
    body->setProperty ("messages", messages);

    return JSON::toString (var (body), true);
}

String ClaudeClient::errorCodeFor (int httpStatus, const String& apiErrorType)
{
    if (httpStatus == 0)                                          return "network";
    if (httpStatus == 401 || httpStatus == 403
        || apiErrorType == "authentication_error"
        || apiErrorType == "permission_error")                    return "auth";
    if (httpStatus == 429 || apiErrorType == "rate_limit_error")  return "rate_limited";
    if (httpStatus == 413 || apiErrorType == "request_too_large") return "prompt_too_large";
    if (httpStatus == 400 || apiErrorType == "invalid_request_error") return "invalid_request";
    return "upstream_error";  // 5xx, 529 overloaded, anything else
}

//==============================================================================
bool ClaudeClient::StreamParser::feed (const char* data, size_t numBytes)
{
    const auto before = text.length();
    pending.append (data, numBytes);

    for (;;)
    {
        // Events are separated by a blank line; tolerate CRLF line endings.
        auto end = pending.find ("\n\n");
        auto sepLength = (size_t) 2;
        const auto crlf = pending.find ("\r\n\r\n");

        if (crlf != std::string::npos && (end == std::string::npos || crlf < end))
        {
            end = crlf;
            sepLength = 4;
        }

        if (end == std::string::npos)
            break;

        handleEvent (pending.substr (0, end));
        pending.erase (0, end + sepLength);
    }

    return text.length() != before;
}

void ClaudeClient::StreamParser::handleEvent (const std::string& block)
{
    std::string dataPayload;
    size_t pos = 0;

    while (pos < block.size())
    {
        auto lineEnd = block.find ('\n', pos);
        if (lineEnd == std::string::npos)
            lineEnd = block.size();

        auto line = block.substr (pos, lineEnd - pos);
        if (! line.empty() && line.back() == '\r')
            line.pop_back();

        if (line.rfind ("data:", 0) == 0)
        {
            auto value = line.substr (5);
            if (! value.empty() && value.front() == ' ')
                value.erase (0, 1);

            if (! dataPayload.empty())
                dataPayload += '\n';
            dataPayload += value;
        }

        pos = lineEnd + 1;
    }

    if (dataPayload.empty())
        return;

    const auto json = JSON::parse (String::fromUTF8 (dataPayload.data(), (int) dataPayload.size()));
    const auto type = json["type"].toString();

    if (type == "content_block_delta")
    {
        const auto& delta = json["delta"];
        if (delta["type"].toString() == "text_delta")
            text += delta["text"].toString();
    }
    else if (type == "message_delta")
    {
        const auto reason = json["delta"]["stop_reason"].toString();
        if (reason.isNotEmpty())
            stopReason = reason;
    }
    else if (type == "message_stop")
    {
        finished = true;
    }
    else if (type == "error")
    {
        errorType = json["error"]["type"].toString();
        errorMessage = json["error"]["message"].toString();
    }
    // message_start, content_block_start/stop, ping and thinking deltas carry nothing the page shows.
}

//==============================================================================
class ClaudeClient::Request final : private Thread
{
public:
    Request (const Callbacks& cb, String requestId, String key, String requestBody)
        : Thread ("Claude request"),
          callbacks (cb), id (std::move (requestId)), apiKey (std::move (key)), body (std::move (requestBody))
    {
        startThread();
    }

    ~Request() override
    {
        cancel();
        stopThread (4000);
    }

    void cancel()
    {
        cancelled->store (true);
        const ScopedLock sl (streamLock);
        if (stream != nullptr)
            stream->cancel();
    }

    bool isDone() const         { return ! isThreadRunning(); }
    const String& getId() const { return id; }

private:
    void run() override
    {
        const auto url = URL (endpoint).withPOSTData (body);

        String headers;
        headers << "Content-Type: application/json\r\n"
                << "x-api-key: " << apiKey << "\r\n"
                << "anthropic-version: " << apiVersion << "\r\n"
                << "anthropic-beta: server-side-fallback-2026-07-01\r\n"
                << "Accept: text/event-stream";

        {
            const ScopedLock sl (streamLock);
            stream = std::make_unique<WebInputStream> (url, true);
            stream->withExtraHeaders (headers).withConnectionTimeout (60000).withNumRedirectsToFollow (0);
        }

        if (! stream->connect (nullptr))
        {
            postError (errorCodeFor (stream->getStatusCode(), {}), "Couldn't reach the Claude API. Check your internet connection.");
            return;
        }

        const auto status = stream->getStatusCode();

        if (status != 200)
        {
            const auto reply = JSON::parse (stream->readEntireStreamAsString());
            const auto apiType = reply["error"]["type"].toString();
            auto message = reply["error"]["message"].toString();
            if (message.isEmpty())
                message = "The Claude API answered with HTTP " + String (status) + ".";

            postError (errorCodeFor (status, apiType), message);
            return;
        }

        StreamParser parser;
        HeapBlock<char> buffer (8192);
        auto lastPost = Time::getMillisecondCounter();

        while (! threadShouldExit() && ! cancelled->load() && ! stream->isExhausted())
        {
            const auto numRead = stream->read (buffer.get(), 8192);
            if (numRead <= 0)
                break;

            if (parser.feed (buffer.get(), (size_t) numRead))
            {
                const auto now = Time::getMillisecondCounter();
                if (now - lastPost > 80)
                {
                    lastPost = now;
                    postText (parser.text);
                }
            }
        }

        if (cancelled->load())
            return;

        if (parser.errorType.isNotEmpty())
            postError (errorCodeFor (500, parser.errorType), parser.errorMessage, parser.text);
        else if (parser.stopReason == "refusal")
            postError ("refused", "Claude declined this request.", {});
        else if (! parser.finished && parser.stopReason.isEmpty())
            postError ("network", "The connection closed before Claude finished.", parser.text);
        else if (parser.text.trim().isEmpty())
            postError ("empty_completion", "Claude returned no text.");
        else
            postDone (parser.text, parser.stopReason == "max_tokens");
    }

    void postText (const String& text)
    {
        MessageManager::callAsync ([cb = callbacks.onText, flag = cancelled, i = id, text]
        {
            if (! flag->load() && cb != nullptr)
                cb (i, text);
        });
    }

    void postDone (const String& text, bool truncated)
    {
        MessageManager::callAsync ([cb = callbacks.onDone, flag = cancelled, i = id, text, truncated]
        {
            if (! flag->load() && cb != nullptr)
                cb (i, text, truncated);
        });
    }

    void postError (const String& code, const String& message, const String& partial = {})
    {
        MessageManager::callAsync ([cb = callbacks.onError, flag = cancelled, i = id, code, message, partial]
        {
            if (! flag->load() && cb != nullptr)
                cb (i, code, message, partial);
        });
    }

    Callbacks callbacks;
    const String id, apiKey, body;
    std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>> (false);
    CriticalSection streamLock;
    std::unique_ptr<WebInputStream> stream;
};

//==============================================================================
ClaudeClient::ClaudeClient (Callbacks cb) : callbacks (std::move (cb)) {}

ClaudeClient::~ClaudeClient()
{
    const ScopedLock sl (lock);
    for (auto& r : requests)
        r->cancel();
    requests.clear();
}

void ClaudeClient::start (const String& id, const String& apiKey, const var& messages, const String& effort)
{
    const ScopedLock sl (lock);

    requests.erase (std::remove_if (requests.begin(), requests.end(),
                                    [] (const auto& r) { return r->isDone(); }),
                    requests.end());

    requests.push_back (std::make_unique<Request> (callbacks, id, apiKey, buildRequestBody (messages, effort, 32000)));
}

void ClaudeClient::cancel (const String& id)
{
    const ScopedLock sl (lock);
    for (auto& r : requests)
        if (r->getId() == id)
            r->cancel();
}
