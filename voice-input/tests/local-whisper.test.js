/**
 * Тесты офлайн-движка local-whisper.js (Node 22, node:test).
 * Запуск: npm test
 */
import { test, beforeEach } from 'node:test'
import assert from 'node:assert/strict'
import { LocalWhisperInput, encodeWav } from '../src/local-whisper.js'

beforeEach(() => {
  delete globalThis.window
  delete globalThis.navigator
})

test('encodeWav создаёт валидный WAV-заголовок', () => {
  const samples = new Float32Array([0, 0.5, -0.5, 1, -1])
  const blob = encodeWav(samples, 16000)
  assert.equal(blob.type, 'audio/wav')
  assert.equal(blob.size, 44 + samples.length * 2)
})

test('encodeWav кодирует тишину в нулевые сэмплы', async () => {
  const blob = encodeWav(new Float32Array(160), 16000)
  const buf = new DataView(await blob.arrayBuffer())
  assert.equal(buf.getUint32(0, false), 0x52494646) // 'RIFF'
  assert.equal(buf.getUint32(8, false), 0x57415645) // 'WAVE'
  assert.equal(buf.getUint32(24, true), 16000) // sample rate
  assert.equal(buf.getUint16(34, true), 16) // bits per sample
  // 160 сэмплов * 2 байта = 320
  assert.equal(buf.getUint32(40, true), 320)
})

test('encodeWav ограничивает значения диапазоном [-1, 1]', async () => {
  const blob = encodeWav(new Float32Array([5, -5]), 8000)
  const buf = new DataView(await blob.arrayBuffer())
  // 0x7FFF для +1, -0x8000 для -1
  assert.equal(buf.getInt16(44, true), 0x7fff)
  assert.equal(buf.getInt16(46, true), -0x8000)
})

test('LocalWhisperInput: настройки по умолчанию', () => {
  const stt = new LocalWhisperInput()
  assert.equal(stt.lang, 'ru')
  assert.equal(stt.model, 'Xenova/whisper-tiny')
  assert.equal(stt.state, 'idle')
  assert.equal(stt.transcript, '')
  assert.equal(stt.isListening, false)
  assert.equal(stt.mode, 'whisper-local')
})

test('LocalWhisperInput: isSupported без window/navigator', () => {
  const s = LocalWhisperInput.isSupported()
  assert.equal(s.getUserMedia, false)
  assert.equal(s.supported, false)
})

test('LocalWhisperInput: reset очищает текст', () => {
  const results = []
  const stt = new LocalWhisperInput({ onResult: (r) => results.push(r) })
  stt.transcript = 'старый'
  stt.reset()
  assert.equal(stt.transcript, '')
  assert.equal(results.at(-1).transcript, '')
})

test('LocalWhisperInput: stop на idle ничего не делает', () => {
  let ended = 0
  const stt = new LocalWhisperInput({ onEnd: () => ended++ })
  stt.stop()
  assert.equal(ended, 0)
  assert.equal(stt.state, 'idle')
})

test('LocalWhisperInput: колбэки привязываются', () => {
  const calls = []
  const stt = new LocalWhisperInput({
    onStateChange: (s) => calls.push(['state', s]),
    onError: (e) => calls.push(['error', e.code]),
    onStart: () => calls.push(['start']),
    onEnd: () => calls.push(['end']),
    onProgress: (i) => calls.push(['progress', i.status]),
  })
  assert.equal(typeof stt.onResult, 'function')
  assert.equal(typeof stt.onStateChange, 'function')
  // просто проверяем, что колбэки вызываются напрямую
  stt.onStateChange('listening')
  stt.onProgress({ status: 'loading-model', progress: 42 })
  assert.deepEqual(calls[0], ['state', 'listening'])
  assert.deepEqual(calls[1], ['progress', 'loading-model'])
})
