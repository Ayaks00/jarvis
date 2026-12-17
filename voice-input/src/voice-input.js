/**
 * voice-input.js — полностью рабочий голосовой ввод (Speech-to-Text)
 * ------------------------------------------------------------------
 * Без зависимостей. Работает из коробки в браузере:
 *   1) Web Speech API (SpeechRecognition) — бесплатно, без ключа, без сервера.
 *      Поддерживается в Chrome / Edge / Safari 14.1+ / Opera.
 *   2) Фолбэк: MediaRecorder + Whisper API — если SpeechRecognition нет,
 *      но задан whisperEndpoint (локальный сервер или OpenAI Whisper).
 *
 * Использование (ES-модуль):
 *   import { VoiceInput } from './voice-input.js'
 *   const vi = new VoiceInput({ lang: 'ru-RU', onResult: r => console.log(r) })
 *   vi.start()
 *
 * Использование (глобально, без модулей):
 *   <script src="voice-input.js"></script>
 *   const vi = new VoiceInput(...)
 *
 * @author vibe-coded for jarvis
 * @license MIT
 */

const getSpeechRecognition = () =>
  typeof window !== 'undefined'
    ? window.SpeechRecognition || window.webkitSpeechRecognition
    : null

const ERROR_MESSAGES_RU = {
  'not-allowed': 'Доступ к микрофону запрещён. Разрешите микрофон в настройках браузера.',
  'service-not-allowed': 'Доступ к микрофону запрещён. Разрешите микрофон в настройках браузера.',
  'no-speech': 'Не удалось распознать речь. Попробуйте говорить громче и ближе к микрофону.',
  'audio-capture': 'Микрофон не найден. Проверьте подключение устройства.',
  'network': 'Ошибка сети при распознавании. Проверьте интернет-соединение.',
  'aborted': 'Распознавание остановлено.',
  'language-not-supported': 'Этот язык не поддерживается браузером.',
  'bad-grammar': 'Ошибка грамматики распознавания.',
  'unsupported': 'Голосовой ввод не поддерживается этим браузером. Используйте Chrome или Edge.',
  'brave-network':
    'Brave отключает речевой сервис Google, поэтому распознавание здесь не работает. ' +
    'Откройте демо в Chrome/Edge/Safari или выберите движок «Офлайн Whisper».',
  'model-error':
    'Не удалось загрузить модель Whisper. Проверьте доступ к HuggingFace и интернет.',
  'transcribe-error': 'Не удалось распознать аудио.',
}

/** Определяем Brave: у него есть webkitSpeechRecognition, но нет Google-бэкенда. */
function isBraveBrowser() {
  if (typeof navigator === 'undefined') return false
  if (navigator.brave && typeof navigator.brave.isBrave === 'function') return true
  return /\bBrave\b/i.test(navigator.userAgent || '')
}

export class VoiceInput {
  /**
   * @param {object} [options]
   * @param {string} [options.lang='ru-RU'] — язык распознавания (BCP-47)
   * @param {boolean} [options.continuous=true] — не останавливаться на паузах
   * @param {boolean} [options.interimResults=true] — показывать промежуточный текст
   * @param {number} [options.maxAlternatives=1] — число альтернатив
   * @param {string} [options.whisperEndpoint] — URL Whisper-сервера (фолбэк)
   * @param {string} [options.whisperApiKey] — ключ для OpenAI Whisper API
   * @param {string} [options.whisperModel='whisper-1'] — модель Whisper
   * @param {(r:{transcript:string, interim:string, isFinal:boolean, confidence:number})=>void} [options.onResult]
   * @param {(state:'idle'|'listening'|'processing'|'error')=>void} [options.onStateChange]
   * @param {(err:{code:string, message:string})=>void} [options.onError]
   * @param {()=>void} [options.onStart]
   * @param {()=>void} [options.onEnd]
   */
  constructor(options = {}) {
    this.lang = options.lang || 'ru-RU'
    this.continuous = options.continuous !== false
    this.interimResults = options.interimResults !== false
    this.maxAlternatives = options.maxAlternatives || 1
    this.whisperEndpoint = options.whisperEndpoint || ''
    this.whisperApiKey = options.whisperApiKey || ''
    this.whisperModel = options.whisperModel || 'whisper-1'

    this.onResult = options.onResult || (() => {})
    this.onStateChange = options.onStateChange || (() => {})
    this.onError = options.onError || (() => {})
    this.onStart = options.onStart || (() => {})
    this.onEnd = options.onEnd || (() => {})

    this.state = 'idle' // idle | listening | processing | error
    this.transcript = '' // финальный текст
    this.interim = '' // промежуточный текст
    this.error = null

    this._recognition = null
    this._mediaRecorder = null
    this._mediaStream = null
    this._chunks = []
    this._shouldStop = false
    this._aborted = false // только destroy() — отменяет отправку в Whisper
    this._endEmitted = false
    this._restartTimer = null
    this._mode = null // 'speech' | 'whisper' | null
  }

  /** Проверка поддержки браузером */
  static isSupported() {
    return {
      speechRecognition: Boolean(getSpeechRecognition()),
      mediaRecorder:
        typeof window !== 'undefined' && 'MediaRecorder' in window,
      getUserMedia:
        typeof window !== 'undefined' &&
        Boolean(navigator.mediaDevices?.getUserMedia),
      get supported() {
        return this.speechRecognition || this.mediaRecorder
      },
    }
  }

  get isListening() {
    return this.state === 'listening' || this.state === 'processing'
  }

  get mode() {
    return this._mode
  }

  _setState(state) {
    this.state = state
    this.onStateChange(state)
  }

  _emitError(code, message) {
    if (code === 'network' && isBraveBrowser()) code = 'brave-network'
    const err = {
      code,
      message: message || ERROR_MESSAGES_RU[code] || `Ошибка голосового ввода: ${code}`,
    }
    this.error = err
    this._setState('error')
    this.onError(err)
    // через короткое время возвращаемся в idle, чтобы можно было нажать ещё раз
    setTimeout(() => {
      if (this.state === 'error') this._setState('idle')
    }, 1500)
  }

  /** Запуск распознавания */
  async start() {
    if (this.isListening) return
    this._shouldStop = false
    this._aborted = false
    this._endEmitted = false
    this.error = null

    const SpeechRecognitionCtor = getSpeechRecognition()
    if (SpeechRecognitionCtor) {
      this._mode = 'speech'
      this._startSpeechRecognition()
    } else if (this.whisperEndpoint) {
      this._mode = 'whisper'
      await this._startWhisperRecorder()
    } else {
      this._mode = null
      this._emitError('unsupported')
      return
    }
  }

  /** Остановка распознавания */
  stop() {
    this._shouldStop = true
    clearTimeout(this._restartTimer)

    if (this._recognition) {
      const rec = this._recognition
      this._recognition = null
      try {
        rec.stop()
      } catch {
        /* noop */
      }
    }

    // В whisper-режиме остановка рекордера запускает отправку на сервер —
    // состояние и onEnd обработает _sendToWhisper().
    if (this._mediaRecorder && this._mediaRecorder.state !== 'inactive') {
      try {
        this._mediaRecorder.stop()
      } catch {
        /* noop */
      }
      return
    }

    this._stopMediaStream()
    if (this.state !== 'error') this._setState('idle')
    if (!this._endEmitted) {
      this._endEmitted = true
      this.onEnd()
    }
  }

  /** Переключение старт/стоп */
  toggle() {
    if (this.isListening) this.stop()
    else this.start()
  }

  /** Сброс текста */
  reset() {
    this.transcript = ''
    this.interim = ''
    this.error = null
    this.onResult({ transcript: '', interim: '', isFinal: true, confidence: 0 })
  }

  destroy() {
    this._aborted = true
    this.stop()
    this._recognition = null
    this._mediaRecorder = null
  }

  // ------------------------------------------------------------------
  // Режим 1: Web Speech API
  // ------------------------------------------------------------------
  _startSpeechRecognition() {
    const rec = new (getSpeechRecognition())()
    this._recognition = rec

    rec.lang = this.lang
    rec.continuous = this.continuous
    rec.interimResults = this.interimResults
    rec.maxAlternatives = this.maxAlternatives

    rec.onstart = () => {
      this._setState('listening')
      this.onStart()
    }

    rec.onresult = (event) => {
      let interim = ''
      let finalText = ''
      let confidence = 0

      for (let i = event.resultIndex; i < event.results.length; i++) {
        const result = event.results[i]
        const alt = result[0]
        if (result.isFinal) {
          finalText = finalText ? `${finalText} ${alt.transcript}` : alt.transcript
          confidence = alt.confidence || 0
        } else {
          interim = interim ? `${interim} ${alt.transcript}` : alt.transcript
        }
      }

      if (finalText) {
        this.transcript = (this.transcript + ' ' + finalText).trim()
        this.interim = ''
        this.onResult({
          transcript: this.transcript,
          interim: '',
          isFinal: true,
          confidence,
        })
      } else if (interim) {
        this.interim = interim
        this.onResult({
          transcript: this.transcript,
          interim,
          isFinal: false,
          confidence: 0,
        })
      }
    }

    rec.onerror = (event) => {
      // 'no-speech' и 'aborted' при continuous — не фатальны, просто перезапустим
      if (event.error === 'no-speech' && this.continuous && !this._shouldStop) {
        this._scheduleRestart()
        return
      }
      if (event.error === 'aborted' && this._shouldStop) return
      this._emitError(event.error)
    }

    rec.onend = () => {
      // В continuous-режиме браузер сам останавливается на паузе —
      // перезапускаем, пока пользователь не нажал «стоп».
      if (this.continuous && !this._shouldStop && this.state === 'listening') {
        this._scheduleRestart()
        return
      }
      this._setState('idle')
      this._endEmitted = true
      this.onEnd()
    }

    try {
      rec.start()
    } catch (e) {
      this._emitError('network', e?.message)
    }
  }

  _scheduleRestart() {
    clearTimeout(this._restartTimer)
    this._restartTimer = setTimeout(() => {
      if (!this._shouldStop && this._recognition) {
        try {
          this._recognition.start()
        } catch {
          /* уже запущен */
        }
      }
    }, 300)
  }

  // ------------------------------------------------------------------
  // Режим 2: MediaRecorder + Whisper (фолбэк)
  // ------------------------------------------------------------------
  async _startWhisperRecorder() {
    try {
      this._mediaStream = await navigator.mediaDevices.getUserMedia({ audio: true })
    } catch (e) {
      this._emitError(
        e?.name === 'NotAllowedError' ? 'not-allowed' : 'audio-capture',
        e?.message
      )
      return
    }

    this._chunks = []
    const mimeType = MediaRecorder.isTypeSupported('audio/webm')
      ? 'audio/webm'
      : ''

    this._mediaRecorder = new MediaRecorder(this._mediaStream, mimeType ? { mimeType } : undefined)
    this._mediaRecorder.ondataavailable = (e) => {
      if (e.data.size > 0) this._chunks.push(e.data)
    }
    this._mediaRecorder.onstop = () => this._sendToWhisper()
    this._mediaRecorder.onstart = () => {
      this._setState('listening')
      this.onStart()
    }
    this._mediaRecorder.onerror = () => this._emitError('network')

    this._mediaRecorder.start()
  }

  async _sendToWhisper() {
    this._stopMediaStream()
    if (this._aborted || !this._chunks.length) {
      this._setState('idle')
      if (!this._endEmitted) {
        this._endEmitted = true
        this.onEnd()
      }
      return
    }

    this._setState('processing')
    const blob = new Blob(this._chunks, { type: this._mediaRecorder?.mimeType || 'audio/webm' })
    const ext = blob.type.includes('webm') ? 'webm' : 'ogg'

    const form = new FormData()
    form.append('file', blob, `audio.${ext}`)
    form.append('model', this.whisperModel)
    form.append('language', this.lang.split('-')[0])

    try {
      const headers = {}
      if (this.whisperApiKey) headers.Authorization = `Bearer ${this.whisperApiKey}`

      const res = await fetch(this.whisperEndpoint, {
        method: 'POST',
        headers,
        body: form,
      })
      if (!res.ok) throw new Error(`Whisper API: HTTP ${res.status}`)

      const data = await res.json()
      const text = (data.text || '').trim()
      if (text) {
        this.transcript = (this.transcript + ' ' + text).trim()
        this.onResult({ transcript: this.transcript, interim: '', isFinal: true, confidence: 1 })
      }
    } catch (e) {
      this._emitError('network', e?.message)
      return
    }

    this._setState('idle')
    if (!this._endEmitted) {
      this._endEmitted = true
      this.onEnd()
    }
  }

  _stopMediaStream() {
    if (this._mediaStream) {
      this._mediaStream.getTracks().forEach((t) => t.stop())
      this._mediaStream = null
    }
  }
}

// Глобальный экспорт для <script> без модулей
if (typeof window !== 'undefined') {
  window.VoiceInput = VoiceInput
}

export default VoiceInput
