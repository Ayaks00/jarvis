/**
 * local-whisper.js — офлайн-распознавание речи через Whisper (Transformers.js)
 * ---------------------------------------------------------------------------
 * Зачем: в Brave (и ряде других браузеров) есть webkitSpeechRecognition,
 * но ОТКЛЮЧЁН Google-бэкенд, поэтому распознавание всегда падает с 'network'.
 * Этот модуль делает распознавание полностью в браузере, без Google и без сервера.
 *
 * Модель Whisper скачивается один раз с HuggingFace и кэшируется в IndexedDB.
 * Работает в Brave / Chrome / Edge / Firefox / Safari.
 *
 * Использование:
 *   import { LocalWhisperInput } from './local-whisper.js'
 *   const stt = new LocalWhisperInput({ lang: 'ru' })
 *   await stt.start()   // начинает запись (первый клик может подгружать модель)
 *   stt.stop()          // останавливает запись и возвращает текст через onResult
 *
 * @license MIT
 */

const DEFAULT_LIBRARY_URL =
  'https://cdn.jsdelivr.net/npm/@xenova/transformers@2.17.2/+esm'

const DEFAULT_MODEL = 'Xenova/whisper-tiny'

/** Код языка → английское название (Whisper ждёт название) */
const LANG_NAMES = {
  ru: 'russian',
  en: 'english',
  uk: 'ukrainian',
  be: 'belarusian',
  de: 'german',
  fr: 'french',
  es: 'spanish',
  it: 'italian',
  pt: 'portuguese',
  pl: 'polish',
  tr: 'turkish',
  fi: 'finnish',
  nl: 'dutch',
  sv: 'swedish',
  cs: 'czech',
  da: 'danish',
  el: 'greek',
  hu: 'hungarian',
  ro: 'romanian',
  sk: 'slovak',
  ar: 'arabic',
  he: 'hebrew',
  hi: 'hindi',
  ja: 'japanese',
  ko: 'korean',
  zh: 'chinese',
  vi: 'vietnamese',
  id: 'indonesian',
}

/** Кодирует Float32-сэмплы в WAV (16-бит PCM, моно). Экспортируем для тестов. */
export function encodeWav(samples, sampleRate) {
  const buffer = new ArrayBuffer(44 + samples.length * 2)
  const view = new DataView(buffer)
  const writeStr = (offset, str) => {
    for (let i = 0; i < str.length; i++) view.setUint8(offset + i, str.charCodeAt(i))
  }
  writeStr(0, 'RIFF')
  view.setUint32(4, 36 + samples.length * 2, true)
  writeStr(8, 'WAVE')
  writeStr(12, 'fmt ')
  view.setUint32(16, 16, true) // fmt chunk size
  view.setUint16(20, 1, true) // PCM
  view.setUint16(22, 1, true) // mono
  view.setUint32(24, sampleRate, true)
  view.setUint32(28, sampleRate * 2, true) // byte rate
  view.setUint16(32, 2, true) // block align
  view.setUint16(34, 16, true) // bits per sample
  writeStr(36, 'data')
  view.setUint32(40, samples.length * 2, true)

  let offset = 44
  for (let i = 0; i < samples.length; i++) {
    const s = Math.max(-1, Math.min(1, samples[i]))
    view.setInt16(offset, s < 0 ? s * 0x8000 : s * 0x7fff, true)
    offset += 2
  }
  return new Blob([view], { type: 'audio/wav' })
}

/** Склеивает массив Float32Array в один. */
function concatChunks(chunks) {
  let total = 0
  for (const c of chunks) total += c.length
  const out = new Float32Array(total)
  let offset = 0
  for (const c of chunks) {
    out.set(c, offset)
    offset += c.length
  }
  return out
}

export class LocalWhisperInput {
  /**
   * @param {object} [options]
   * @param {string} [options.lang='ru'] — код языка (ru, en, ...)
   * @param {string} [options.model='Xenova/whisper-tiny'] — модель HF
   * @param {string} [options.libraryUrl] — URL библиотеки Transformers.js
   * @param {boolean} [options.autoLanguage=true] — не форсировать язык (автодетект)
   * @param {(info:{status:'loading-model'|'ready'|'recording'|'transcribing', progress?:number})=>void} [options.onProgress]
   * Плюс те же колбэки, что у VoiceInput: onResult, onStateChange, onError, onStart, onEnd
   */
  constructor(options = {}) {
    this.lang = options.lang || 'ru'
    this.model = options.model || DEFAULT_MODEL
    this.libraryUrl = options.libraryUrl || DEFAULT_LIBRARY_URL
    this.autoLanguage = options.autoLanguage !== false

    this.onResult = options.onResult || (() => {})
    this.onStateChange = options.onStateChange || (() => {})
    this.onError = options.onError || (() => {})
    this.onStart = options.onStart || (() => {})
    this.onEnd = options.onEnd || (() => {})
    this.onProgress = options.onProgress || (() => {})

    this.state = 'idle' // idle | loading | listening | processing | error
    this.transcript = ''
    this.interim = ''
    this.error = null

    this._pipeline = null
    this._loading = null
    this._stream = null
    this._audioCtx = null
    this._source = null
    this._processor = null
    this._gain = null
    this._chunks = []
    this._objectUrl = null
  }

  static isSupported() {
    const gsm =
      typeof navigator !== 'undefined' && !!navigator.mediaDevices?.getUserMedia
    const audioCtx =
      typeof window !== 'undefined' &&
      !!(window.AudioContext || window.webkitAudioContext)
    const worklet =
      typeof window !== 'undefined' &&
      !!window.AudioWorkletNode
    return {
      getUserMedia: gsm,
      audioContext: audioCtx,
      audioWorklet: worklet,
      supported: gsm && audioCtx,
    }
  }

  get isListening() {
    return this.state === 'listening' || this.state === 'processing' || this.state === 'loading'
  }

  get mode() {
    return 'whisper-local'
  }

  _setState(state, extra = {}) {
    this.state = state
    this.onStateChange(state, extra)
  }

  _emitError(code, message) {
    this.error = { code, message }
    this._setState('error')
    this.onError(this.error)
    setTimeout(() => {
      if (this.state === 'error') this._setState('idle')
    }, 2500)
  }

  _report(status, progress) {
    this.onProgress({ status, progress })
  }

  async _loadPipeline() {
    if (this._pipeline) return this._pipeline
    if (!this._loading) {
      this._loading = (async () => {
        this._report('loading-model', 0)
        const mod = await import(/* @vite-ignore */ this.libraryUrl)
        const { pipeline, env } = mod
        env.allowLocalModels = false
        // Многопоточность требует COOP/COEP-заголовков (SharedArrayBuffer) —
        // на localhost их нет, поэтому один поток.
        if (env.backends?.onnx?.wasm) {
          env.backends.onnx.wasm.numThreads = 1
        }
        const p = await pipeline('automatic-speech-recognition', this.model, {
          progress_callback: (progress) => {
            if (progress.status === 'progress' && progress.total) {
              this._report('loading-model', Math.round((progress.loaded / progress.total) * 100))
            } else if (progress.status === 'ready') {
              this._report('loading-model', 100)
            }
          },
        })
        this._report('ready', 100)
        return p
      })().finally(() => {
        this._loading = null
      })
    }
    return this._loading
  }

  async start() {
    if (this.isListening) return
    this.error = null
    this._setState('loading')
    try {
      await this._loadPipeline()
    } catch (e) {
      this._emitError(
        'model-error',
        'Не удалось загрузить модель Whisper. Проверьте доступ к HuggingFace и интернет.'
      )
      return
    }

    try {
      await this._startRecording()
    } catch (e) {
      if (this._stream) {
        this._stream.getTracks().forEach((t) => t.stop())
        this._stream = null
      }
      this._emitError(
        e?.name === 'NotAllowedError' ? 'not-allowed' : 'audio-capture',
        e?.message
      )
      return
    }
  }

  async _startRecording() {
    this._stream = await navigator.mediaDevices.getUserMedia({
      audio: { echoCancellation: true, noiseSuppression: true },
    })

    const Ctor = window.AudioContext || window.webkitAudioContext
    const ctx = new Ctor()
    this._audioCtx = ctx
    this._chunks = []

    const source = ctx.createMediaStreamSource(this._stream)
    this._source = source

    // Качаем минимальный AudioWorklet-процессор через Blob, чтобы не держать
    // отдельный файл. Fallback — ScriptProcessor.
    let node = null
    if (window.AudioWorkletNode) {
      try {
        const code =
          'class Rec extends AudioWorkletProcessor{process(i){const c=i[0]&&i[0][0];' +
          'if(c)this.port.postMessage(new Float32Array(c));return true}}' +
          "registerProcessor('jarvis-rec',Rec)"
        const url = URL.createObjectURL(new Blob([code], { type: 'application/javascript' }))
        await ctx.audioWorklet.addModule(url)
        URL.revokeObjectURL(url)
        node = new AudioWorkletNode(ctx, 'jarvis-rec')
        node.port.onmessage = (e) => this._chunks.push(e.data)
      } catch {
        node = null
      }
    }

    if (!node) {
      node = ctx.createScriptProcessor(4096, 1, 1)
      node.onaudioprocess = (e) => {
        this._chunks.push(new Float32Array(e.inputBuffer.getChannelData(0)))
      }
    }

    // Нулевой гейн, чтобы не было эха микрофона в динамики.
    const gain = ctx.createGain()
    gain.gain.value = 0
    source.connect(node)
    node.connect(gain)
    gain.connect(ctx.destination)

    this._processor = node
    this._gain = gain
    this._setState('listening')
    this.onStart()
  }

  stop() {
    if (this.state === 'idle' || this.state === 'error') return
    // Если модель ещё грузится — просто отменяем ожидание.
    if (this.state === 'loading') {
      this._setState('idle')
      this.onEnd()
      return
    }
    const ctx = this._audioCtx
    const chunks = this._chunks

    try {
      this._source?.disconnect()
    } catch { /* noop */ }
    try {
      this._processor?.disconnect()
    } catch { /* noop */ }
    try {
      this._gain?.disconnect()
    } catch { /* noop */ }
    if (this._stream) {
      this._stream.getTracks().forEach((t) => t.stop())
      this._stream = null
    }

    const sampleRate = ctx?.sampleRate || 16000
    const samples = concatChunks(chunks)
    this._chunks = []

    if (!samples.length) {
      this._setState('idle')
      this.onEnd()
      return
    }

    this._setState('processing')
    void this._transcribe(samples, sampleRate)
  }

  async _transcribe(samples, sampleRate) {
    try {
      const wav = encodeWav(samples, sampleRate)
      if (this._objectUrl) URL.revokeObjectURL(this._objectUrl)
      this._objectUrl = URL.createObjectURL(wav)

      const pipeline = await this._loadPipeline()
      const kwargs = {}
      if (!this.autoLanguage) {
        const name = LANG_NAMES[this.lang]
        if (name) kwargs.language = name
        kwargs.task = 'transcribe'
      }

      this._report('transcribing', 0)
      const result = await pipeline(this._objectUrl, kwargs)
      this._report('ready', 100)

      const text = (result?.text || '').trim()
      if (text) {
        this.transcript = (this.transcript + ' ' + text).trim()
        this.onResult({ transcript: this.transcript, interim: '', isFinal: true, confidence: 1 })
      }
    } catch (e) {
      this._emitError('transcribe-error', 'Ошибка распознавания: ' + (e?.message || e))
      return
    }

    try {
      await this._audioCtx?.close()
    } catch { /* noop */ }
    this._audioCtx = null
    this._setState('idle')
    this.onEnd()
  }

  toggle() {
    if (this.isListening) this.stop()
    else this.start()
  }

  reset() {
    this.transcript = ''
    this.interim = ''
    this.error = null
    this.onResult({ transcript: '', interim: '', isFinal: true, confidence: 0 })
  }

  destroy() {
    this.stop()
    if (this._audioCtx) {
      try {
        void this._audioCtx.close()
      } catch { /* noop */ }
    }
    if (this._objectUrl) URL.revokeObjectURL(this._objectUrl)
    this._pipeline = null
  }
}

export default LocalWhisperInput
