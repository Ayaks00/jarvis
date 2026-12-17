/**
 * Тесты ядра voice-input.js (Node 22, node:test).
 * Запуск: npm test   (из папки voice-input)
 *
 * Мокаем window/navigator/SpeechRecognition/MediaRecorder, чтобы проверить
 * логику без реального микрофона.
 */
import { test, beforeEach, afterEach } from 'node:test'
import assert from 'node:assert/strict'

let VoiceInput
let recognitionInstances = []

class FakeSpeechRecognition {
  constructor() {
    this.lang = ''
    this.continuous = false
    this.interimResults = false
    this.maxAlternatives = 1
    this.started = false
    this.onstart = null
    this.onend = null
    this.onresult = null
    this.onerror = null
    recognitionInstances.push(this)
  }
  start() {
    this.started = true
    this.onstart?.()
  }
  stop() {
    this.started = false
    this.onend?.()
  }
  emitResult(results, resultIndex = 0) {
    this.onresult?.({ results, resultIndex })
  }
  emitError(error) {
    this.onerror?.({ error })
  }
}

class FakeMediaRecorder {
  constructor(stream, options) {
    this.stream = stream
    this.mimeType = options?.mimeType || ''
    this.state = 'inactive'
    this.chunks = []
  }
  static isTypeSupported() {
    return true
  }
  start() {
    this.state = 'recording'
    this.onstart?.()
  }
  stop() {
    this.state = 'inactive'
    this.ondataavailable?.({ data: new Blob(['audio']) })
    this.onstop?.()
  }
}

const fakeStream = { getTracks: () => [{ stop() {} }] }

beforeEach(async () => {
  recognitionInstances = []

  const win = {
    SpeechRecognition: FakeSpeechRecognition,
    MediaRecorder: FakeMediaRecorder,
  }
  Object.defineProperty(globalThis, 'window', { value: win, writable: true, configurable: true })
  Object.defineProperty(globalThis, 'navigator', {
    value: {
      mediaDevices: {
        getUserMedia: async () => fakeStream,
      },
    },
    writable: true,
    configurable: true,
  })
  Object.defineProperty(globalThis, 'MediaRecorder', {
    value: FakeMediaRecorder,
    writable: true,
    configurable: true,
  })

  if (!VoiceInput) {
    VoiceInput = (await import('../src/voice-input.js')).VoiceInput
  }
})

afterEach(() => {
  delete globalThis.window
  delete globalThis.navigator
  delete globalThis.MediaRecorder
  delete globalThis.fetch
})

test('isSupported отражает наличие SpeechRecognition', () => {
  const s = VoiceInput.isSupported()
  assert.equal(s.speechRecognition, true)
  assert.equal(s.mediaRecorder, true)
  assert.equal(s.getUserMedia, true)
  assert.equal(s.supported, true)
})

test('конструктор применяет настройки по умолчанию', () => {
  const vi = new VoiceInput()
  assert.equal(vi.lang, 'ru-RU')
  assert.equal(vi.continuous, true)
  assert.equal(vi.interimResults, true)
  assert.equal(vi.state, 'idle')
})

test('start запускает SpeechRecognition и переводит в listening', async () => {
  const vi = new VoiceInput()
  await vi.start()
  assert.equal(recognitionInstances.length, 1)
  const rec = recognitionInstances[0]
  assert.equal(rec.started, true)
  assert.equal(rec.lang, 'ru-RU')
  assert.equal(rec.continuous, true)
  assert.equal(vi.state, 'listening')
  vi.stop()
})

test('финальный результат склеивается в transcript', async () => {
  const results = []
  const vi = new VoiceInput({ onResult: (r) => results.push(r) })
  await vi.start()
  const rec = recognitionInstances[0]
  rec.emitResult([
    { isFinal: true, 0: { transcript: 'Привет', confidence: 0.9 } },
    { isFinal: true, 0: { transcript: 'мир', confidence: 0.8 } },
  ])
  assert.equal(vi.transcript, 'Привет мир')
  const last = results.at(-1)
  assert.equal(last.isFinal, true)
  assert.equal(last.transcript, 'Привет мир')
  vi.stop()
})

test('промежуточный результат попадает в interim', async () => {
  const results = []
  const vi = new VoiceInput({ onResult: (r) => results.push(r) })
  await vi.start()
  const rec = recognitionInstances[0]
  rec.emitResult([{ isFinal: false, 0: { transcript: 'прив', confidence: 0 } }])
  assert.equal(vi.interim, 'прив')
  assert.equal(results.at(-1).isFinal, false)
  vi.stop()
})

test('stop переводит в idle и вызывает onEnd', async () => {
  let ended = 0
  const vi = new VoiceInput({ onEnd: () => ended++ })
  await vi.start()
  vi.stop()
  assert.equal(vi.state, 'idle')
  assert.equal(ended, 1)
})

test('reset очищает текст', async () => {
  const vi = new VoiceInput()
  vi.transcript = 'старый текст'
  vi.reset()
  assert.equal(vi.transcript, '')
})

test('нет SpeechRecognition и нет whisperEndpoint → ошибка unsupported', async () => {
  delete window.SpeechRecognition
  const errors = []
  const vi = new VoiceInput({ onError: (e) => errors.push(e) })
  await vi.start()
  assert.equal(vi.state, 'error')
  assert.equal(errors[0].code, 'unsupported')
  assert.match(errors[0].message, /не поддерживается/i)
})

test('no-speech в continuous-режиме не роняет состояние', async () => {
  const vi = new VoiceInput()
  await vi.start()
  recognitionInstances[0].emitError('no-speech')
  assert.equal(vi.state, 'listening')
  vi.stop()
})

test('ошибка доступа к микрофону попадает в onError и state=error', async () => {
  const errors = []
  const vi = new VoiceInput({ onError: (e) => errors.push(e) })
  await vi.start()
  recognitionInstances[0].emitError('not-allowed')
  assert.equal(vi.state, 'error')
  assert.equal(errors[0].code, 'not-allowed')
  assert.match(errors[0].message, /микрофон/i)
})

test('toggle стартует и останавливает', async () => {
  const vi = new VoiceInput()
  vi.toggle()
  assert.equal(vi.isListening, true)
  vi.toggle()
  assert.equal(vi.isListening, false)
})

test('whisper-режим записывает и отправляет на endpoint', async () => {
  delete window.SpeechRecognition

  const sent = []
  globalThis.fetch = async (url, opts) => {
    sent.push({ url, opts })
    return { ok: true, json: async () => ({ text: 'распознанный текст' }) }
  }

  const results = []
  const vi = new VoiceInput({
    whisperEndpoint: 'http://localhost:9000/v1/audio/transcriptions',
    onResult: (r) => results.push(r),
  })
  await vi.start()
  assert.equal(vi.mode, 'whisper')
  assert.equal(vi.state, 'listening')

  vi.stop()
  await new Promise((r) => setTimeout(r, 20))

  assert.equal(sent.length, 1)
  assert.equal(sent[0].url, 'http://localhost:9000/v1/audio/transcriptions')
  assert.equal(vi.transcript, 'распознанный текст')
  assert.equal(results.at(-1).isFinal, true)
})

test('whisper-режим: HTTP-ошибка → onError', async () => {
  delete window.SpeechRecognition
  globalThis.fetch = async () => ({ ok: false, status: 500 })

  const errors = []
  const vi = new VoiceInput({
    whisperEndpoint: 'http://localhost:9000/v1/audio/transcriptions',
    onError: (e) => errors.push(e),
  })
  await vi.start()
  vi.stop()
  await new Promise((r) => setTimeout(r, 20))
  assert.equal(errors[0].code, 'network')
})
