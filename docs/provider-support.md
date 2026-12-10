# Hosted API providers: what Cinder supports and what it would need

The installer lets every part of Cinder run locally or through an API. It only offers what Cinder can actually do today. Everything else shows up as "coming soon", with the reason, and this page lists what the bot would need for it. The provider list lives in [`providers.json`](../providers.json).

## Works today

| part | how | env the installer writes |
|---|---|---|
| chat and vision | any Ollama server, for example another machine with a GPU. Cinder talks the Ollama API (`/api/chat`), so it works with any server that speaks it | `OLLAMA_URL`, `LOCAL_MODEL`, `VISION_MODEL` |
| chat | OpenAI, DeepSeek, OpenRouter, Groq, Together, Mistral, Gemini's OpenAI endpoint or any OpenAI-compatible server (`/chat/completions` with tools), Anthropic (`/v1/messages`) | `LLM_PROVIDER`, `LLM_BASE_URL`, `LLM_API_KEY`, `LLM_MODEL` |
| vision | the same, except DeepSeek (no image input) | `VISION_PROVIDER`, `VISION_BASE_URL`, `VISION_API_KEY`, `VISION_MODEL` |
| speech to text, voice, pictures | Cinder's own services (cinder-ui `services/`) running on another machine | `WHISPER_URL`, `TTS_URL`, `IMAGE_URL` |
| speech to text | OpenAI, Groq, Together or any OpenAI-compatible server (`/audio/transcriptions`) | `WHISPER_PROVIDER`, `WHISPER_BASE_URL`, `WHISPER_API_KEY`, `WHISPER_MODEL`, `WHISPER_HOTWORDS` |
| voice | OpenAI, Groq, Together or any OpenAI-compatible server (`/audio/speech`), ElevenLabs | `TTS_PROVIDER`, `TTS_BASE_URL`, `TTS_API_KEY`, `TTS_MODEL`, `TTS_VOICE` |
| pictures | OpenAI, Together or any OpenAI-compatible server (`/images/generations`) | `IMAGE_PROVIDER`, `IMAGE_BASE_URL`, `IMAGE_API_KEY`, `IMAGE_MODEL` |
| helper for hard questions | any of the chat providers, used by her `think_deeper` tool | `HELPER_PROVIDER`, `HELPER_BASE_URL`, `HELPER_API_KEY`, `HELPER_MODEL` (`DEEPSEEK_API_KEY` too when it's DeepSeek) |

For hosted speech, voice and pictures the installer writes the local `WHISPER_URL`/`TTS_URL`/`IMAGE_URL` defaults (unused) and installs no local service for that part. The bot's `docs/providers.md` lists per provider what is sent and what changes. In short:
- Speech to text keeps her name hint, language, the local server's ghost-line list and its segment filter (when the model returns segments). The local voice-activity pass is lost.
- Voice keeps the text cleaning, the sound tags (as words) and her pitch and tempo chain (run with ffmpeg in the bot). Her Piper voice is replaced by the provider's voice.
- Pictures keep her look text on selfies and run the minor, real-person and sexual-content checks in the bot before any prompt leaves. Reference pictures, her look LoRA and progress messages are lost. `IMAGE_MAX_PER_HOUR` (default 20) caps paid pictures.
- The installer's key and voice fields: `ak_stt`, `ak_tts`, `ak_image` (secrets, only in `cinder.env`) and `av_tts`. ElevenLabs is probed with `xi-api-key`, the rest with `Authorization: Bearer`.

For hosted chat and vision the installer skips Ollama and the model pulls unless the other part still uses Ollama. `LLM_PROVIDER` and the others get the provider's id from `providers.json`, which is the same name Cinder uses. The bot's `docs/providers.md` lists what changes:
- Her trained local model isn't used, so the persona sounds more generic and training is off.
- Every reply sends her persona, recent chat and the tool list, so it costs per token.
- How well tools get called depends on the model.
- The installer's key fields: `ak_chat`, `ak_vision` (only asked when vision uses another provider or address than chat) and the helper key (state name `deepseek`). Anthropic is probed with `x-api-key` and `anthropic-version`.

Limits that come from Cinder:
- When chat and vision both use Ollama, they share one `OLLAMA_URL`.

## Not supported yet

Every part has a working option now. Providers marked `"no"` for a part (for example DeepSeek for vision) don't offer that API.

## Once Cinder supports one of these

1. Flip the part from `"soon"` to `"ok"` for that provider in `providers.json`.
2. Add the env vars it needs to `render_env` in `src/cfg.c`.
3. Add a test in `tests/core_test.c`.
