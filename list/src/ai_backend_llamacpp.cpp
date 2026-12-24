/*
 * vibe-player
 * list/src/ai_backend_llamacpp.cpp
 *
 * Copyright (c) 2025-2026 Rick Weyrauch
 * SPDX-License-Identifier: MIT
 */

#include "ai_backend_llamacpp.h"
#include "ai_prompt_builder.h"
#include "text_util.h"

#include <llama.h>
#include <spdlog/spdlog.h>
#include <filesystem>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <utility>

namespace
{
// llama.cpp and ggml log every step of loading a model (over a thousand lines)
// to stderr unless given a handler. Send their messages to our log instead:
// errors also go to the user, warnings to the log, and the rest to the log only
// with --verbose. Messages can arrive in pieces (GGML_LOG_LEVEL_CONT), so
// collect them into whole lines first.
std::mutex g_llama_log_mutex;
std::string g_llama_log_line;
Reporter g_llama_reporter;
ggml_log_level g_llama_log_level = GGML_LOG_LEVEL_INFO;

void EmitLlamaLogLine(ggml_log_level level, const std::string &line)
{
    if (line.find_first_not_of(" \t\r.") == std::string::npos)
    {
        return; // blank lines and the progress dots printed while loading
    }
    switch (level)
    {
    case GGML_LOG_LEVEL_ERROR:
        spdlog::error("llama.cpp: {}", line);
        g_llama_reporter.error("llama.cpp: " + SafeText(line));
        break;
    case GGML_LOG_LEVEL_WARN:
        spdlog::warn("llama.cpp: {}", line);
        break;
    default:
        spdlog::debug("llama.cpp: {}", line);
        break;
    }
}

void LlamaLogCallback(ggml_log_level level, const char *text, void * /*user_data*/)
{
    std::lock_guard<std::mutex> lock(g_llama_log_mutex);
    if (level != GGML_LOG_LEVEL_CONT)
    {
        if (!g_llama_log_line.empty())
        {
            EmitLlamaLogLine(g_llama_log_level, g_llama_log_line);
            g_llama_log_line.clear();
        }
        g_llama_log_level = level;
    }
    g_llama_log_line += text ? text : "";
    size_t newline = 0;
    while ((newline = g_llama_log_line.find('\n')) != std::string::npos)
    {
        EmitLlamaLogLine(g_llama_log_level, g_llama_log_line.substr(0, newline));
        g_llama_log_line.erase(0, newline + 1);
    }
}
} // namespace

LlamaCppBackend::LlamaCppBackend(std::string model_path)
    : model_path_(std::move(model_path))
{
}

LlamaCppBackend::~LlamaCppBackend()
{
    cleanup();
}

bool LlamaCppBackend::validate(std::string &error_message) const
{
    namespace fs = std::filesystem;

    std::error_code ec;
    const fs::file_status status = fs::status(model_path_, ec);
    if (status.type() == fs::file_type::not_found)
    {
        error_message = "Model file not found: " + SafeText(model_path_);
        return false;
    }
    if (ec)
    {
        error_message = "Can't open the model file " + SafeText(model_path_) + ": " + ec.message();
        return false;
    }
    if (!fs::is_regular_file(status))
    {
        error_message = "Model path is not a file: " + SafeText(model_path_);
        return false;
    }

    return true;
}

bool LlamaCppBackend::initializeModel()
{
    if (initialized_)
    {
        spdlog::debug("Model already initialized");
        return true;
    }

    spdlog::info("Initializing llama.cpp backend");
    spdlog::debug("Loading model from: {}", model_path_);

    // Route llama.cpp's and ggml's logging through spdlog, then initialize
    llama_log_set(LlamaLogCallback, nullptr);
    llama_backend_init();

    // Load model
    llama_model_params model_params = llama_model_default_params();
    model_params.n_gpu_layers = 0; // CPU only for now
    model_params.progress_callback = [](float /*progress*/, void *stop)
    { return !static_cast<const std::stop_token *>(stop)->stop_requested(); };
    model_params.progress_callback_user_data = &stop_;

    model_ = llama_model_load_from_file(model_path_.c_str(), model_params);
    if (!model_ && stop_.stop_requested())
    {
        return false;
    }
    if (!model_)
    {
        spdlog::error("Failed to load model from {}", model_path_);
        reporter_.error("Failed to load model from " + SafeText(model_path_));
        return false;
    }

    spdlog::info("Model loaded successfully");

    // Create context
    llama_context_params ctx_params = llama_context_default_params();
    ctx_params.n_ctx = config_.context_size;
    ctx_params.n_threads = config_.threads;
    ctx_params.n_threads_batch = config_.threads;

    spdlog::debug("Creating llama context with {} context size, {} threads",
                  config_.context_size, config_.threads);

    ctx_ = llama_init_from_model(model_, ctx_params);
    if (!ctx_)
    {
        spdlog::error("Failed to create llama context");
        reporter_.error("Failed to create llama context");
        llama_model_free(model_);
        model_ = nullptr;
        return false;
    }

    // stop_ is a member, so this also sees the token of a later generate()
    llama_set_abort_callback(
        ctx_, [](void *stop) { return static_cast<const std::stop_token *>(stop)->stop_requested(); }, &stop_);

    spdlog::info("llama.cpp backend initialized successfully");
    initialized_ = true;
    return true;
}

void LlamaCppBackend::cleanup()
{
    if (ctx_)
    {
        llama_free(ctx_);
        ctx_ = nullptr;
    }
    if (model_)
    {
        llama_model_free(model_);
        model_ = nullptr;
    }
    if (initialized_)
    {
        llama_backend_free();
        initialized_ = false;
    }
}

std::string LlamaCppBackend::generateText(const std::string &prompt, const StreamCallback &stream_callback)
{
    spdlog::debug("Entering generateText()");

    if (!initialized_)
    {
        spdlog::debug("Model not initialized, initializing now...");
        if (!initializeModel())
        {
            spdlog::error("Failed to initialize model");
            return "";
        }
        spdlog::debug("Model initialized successfully");
    }

    spdlog::debug("Generating text with prompt length: {} chars", prompt.length());
    spdlog::debug("First 200 chars of prompt: {}", prompt.substr(0, std::min(size_t(200), prompt.length())));

    // Get vocab from model
    spdlog::debug("Getting vocab from model");
    const llama_vocab *vocab = llama_model_get_vocab(model_);
    if (!vocab)
    {
        spdlog::error("Failed to get vocab from model");
        return "";
    }

    // Tokenize prompt
    spdlog::debug("Tokenizing prompt...");

    std::vector<llama_token> tokens;
    const int n_prompt_tokens = -llama_tokenize(vocab, prompt.c_str(), prompt.length(),
                                                nullptr, 0, true, true);

    if (n_prompt_tokens <= 0)
    {
        spdlog::error("Failed to tokenize prompt, got {} tokens", n_prompt_tokens);
        return "";
    }

    tokens.resize(n_prompt_tokens);
    llama_tokenize(vocab, prompt.c_str(), prompt.length(),
                   tokens.data(), tokens.size(), true, true);

    spdlog::debug("Tokenized prompt into {} tokens", tokens.size());

    // Check if prompt fits in context
    if ((int)tokens.size() >= config_.context_size)
    {
        reporter_.error("Prompt too long (" + std::to_string(tokens.size()) + " tokens, max " +
                        std::to_string(config_.context_size) + ")");
        return "";
    }

    // The batch holds at most llama_n_batch() tokens, so the prompt is fed in
    // chunks. Positions are tracked here; logits are requested only for the
    // last token of each chunk, which leaves the final prompt token's logits
    // ready for sampling.
    llama_batch_ext *batch = llama_batch_ext_init(ctx_);
    if (!batch)
    {
        reporter_.error("Failed to allocate batch");
        return "";
    }

    // Each call is a complete, independent prompt: start from an empty KV
    // cache so positions can begin at 0.
    llama_memory_clear(llama_get_memory(ctx_), true);

    llama_pos n_past = 0;
    auto decode_tokens = [&](const llama_token *toks, size_t count) -> bool
    {
        const size_t max_batch = llama_n_batch(ctx_);
        for (size_t start = 0; start < count; start += max_batch)
        {
            const size_t n = std::min(max_batch, count - start);
            llama_batch_ext_clear(batch);
            int32_t idx = -1;
            for (size_t i = 0; i < n; ++i)
            {
                idx = llama_batch_ext_add_token(batch, 0, toks[start + i]);
                if (idx < 0)
                {
                    spdlog::error("Failed to add token to batch (error {})", idx);
                    return false;
                }
                const llama_pos pos = n_past + static_cast<llama_pos>(i);
                llama_batch_ext_set_pos(batch, idx, &pos);
            }
            llama_batch_ext_set_output_logits(batch, idx, true);

            const int32_t rc = llama_process(ctx_, LLAMA_PROCESS_TYPE_DECODE, batch);
            if (stop_.stop_requested())
            {
                return false;
            }
            if (rc != 0)
            {
                spdlog::error("llama_process failed with code {}", rc);
                return false;
            }
            n_past += static_cast<llama_pos>(n);
        }
        return true;
    };

    // Evaluate the prompt
    if (!decode_tokens(tokens.data(), tokens.size()))
    {
        if (!stop_.stop_requested())
        {
            reporter_.error("Failed to evaluate prompt");
        }
        llama_batch_ext_free(batch);
        return "";
    }

    // Create sampler chain with better defaults
    llama_sampler *sampler = llama_sampler_chain_init(llama_sampler_chain_default_params());

    // Add top-k sampling (k=40 is a good default)
    llama_sampler_chain_add(sampler, llama_sampler_init_top_k(40));

    // Add top-p (nucleus) sampling (p=0.95 is a good default)
    llama_sampler_chain_add(sampler, llama_sampler_init_top_p(0.95f, 1));

    // Add temperature scaling
    llama_sampler_chain_add(sampler, llama_sampler_init_temp(config_.temperature));

    // Add distribution sampling (final step)
    llama_sampler_chain_add(sampler, llama_sampler_init_dist(LLAMA_DEFAULT_SEED));

    // Generate tokens
    std::string generated_text;
    int n_generated = 0;
    const int n_ctx = llama_n_ctx(ctx_);
    int n_cur = tokens.size();

    spdlog::debug("Starting token generation. Prompt tokens: {}, Max tokens: {}, Context size: {}",
                  n_cur, config_.max_tokens, n_ctx);

    while (n_generated < config_.max_tokens)
    {
        // Sample next token from the last computed logits
        // We use -1 to indicate we want the last logits in the context
        llama_token new_token = llama_sampler_sample(sampler, ctx_, -1);

        spdlog::debug("Generated token {}: id={}", n_generated, new_token);

        // Check for EOS
        if (llama_vocab_is_eog(vocab, new_token))
        {
            spdlog::debug("End of generation token received after {} tokens", n_generated);
            break;
        }

        // Convert token to text
        char buf[256];
        int n = llama_token_to_piece(vocab, new_token, buf, sizeof(buf), 0, true);
        if (n < 0)
        {
            reporter_.error("Failed to convert token to text");
            break;
        }

        std::string token_text(buf, n);
        generated_text += token_text;

        // Stream callback
        if (stream_callback)
        {
            stream_callback(token_text, false);
        }

        // Check if we've reached context limit
        if (n_cur >= n_ctx)
        {
            reporter_.warning("Reached context limit");
            break;
        }

        // Evaluate the new token at the next position
        if (!decode_tokens(&new_token, 1))
        {
            if (!stop_.stop_requested())
            {
                reporter_.error("Failed to decode");
            }
            break;
        }

        n_cur++;
        n_generated++;
    }

    // Final stream callback
    if (stream_callback)
    {
        stream_callback(generated_text, true);
    }

    // Cleanup
    llama_sampler_free(sampler);
    llama_batch_ext_free(batch);

    spdlog::debug("Token generation complete. Generated {} tokens, {} characters",
                  n_generated, generated_text.length());

    if (generated_text.empty())
    {
        spdlog::warn("Generated text is empty - model may have immediately produced EOS token");
    }

    return generated_text;
}

std::optional<std::vector<std::string>> LlamaCppBackend::generate(
    const std::string &user_prompt,
    const std::vector<TrackMetadata> &library_metadata,
    StreamCallback stream_callback,
    bool /*verbose*/,
    const TrackMetadata *like)
{

    {
        const std::lock_guard<std::mutex> lock(g_llama_log_mutex);
        g_llama_reporter = reporter_;
    }

    if (library_metadata.empty())
    {
        reporter_.error("No tracks in library");
        return std::nullopt;
    }

    // Build prompt and get sampled indices
    std::vector<size_t> sampled_indices;
    PromptConfig config;
    config.max_tracks_in_prompt = 50; // More conservative for local models
    config.track_count = track_count_;
    config.variety = variety_;
    config.current = current_;
    config.pinned = pinned_;
    std::string prompt = AIPromptBuilder::buildPrompt(
        user_prompt, library_metadata, sampled_indices, config, like);

    // Log debug information
    spdlog::info("llama.cpp Backend: Generating playlist for prompt: '{}'", user_prompt);
    spdlog::debug("Sampled {} tracks from {} total tracks", sampled_indices.size(), library_metadata.size());
    spdlog::debug("AI Prompt:\n{}", prompt);
    spdlog::debug("Using model: {}", model_path_);
    spdlog::debug("Context size: {}, Threads: {}", config_.context_size, config_.threads);

    // Flush logs before potentially crashing operation
    spdlog::default_logger()->flush();

    reporter_.info("Generating playlist with llama.cpp...");

    // Generate text with streaming
    spdlog::debug("About to call generateText()");
    spdlog::default_logger()->flush();

    std::string response_text;
    try
    {
        response_text = generateText(prompt, stream_callback);
    }
    catch (const std::exception &e)
    {
        spdlog::error("Exception in generateText: {}", e.what());
        reporter_.error(std::string("Exception during generation: ") + e.what());
        return std::nullopt;
    }
    catch (...)
    {
        spdlog::error("Unknown exception in generateText");
        reporter_.error("Unknown exception during generation");
        return std::nullopt;
    }

    if (stop_.stop_requested())
    {
        return std::nullopt;
    }

    if (response_text.empty())
    {
        spdlog::error("llama.cpp failed to generate response");
        reporter_.error("Failed to generate response");
        return std::nullopt;
    }

    spdlog::debug("llama.cpp response:\n{}", response_text);

    // Parse response
    auto playlist = AIPromptBuilder::parseJsonResponse(response_text, sampled_indices, reporter_);

    if (playlist.empty())
    {
        spdlog::error("Generated empty playlist");
        reporter_.error("Generated empty playlist");
        return std::nullopt;
    }

    spdlog::info("Successfully generated playlist with {} tracks", playlist.size());
    return playlist;
}
