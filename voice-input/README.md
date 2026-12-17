# 🎙️ JARVIS · Голосовой ввод (Speech-to-Text)

Полностью рабочий голосовой ввод в браузере — **без зависимостей и без сборки**.
Ядро — чистый JavaScript (ES-модуль + глобальная переменная), в комплекте React-компонент
и хук, стили, живое демо и тесты.

```
voice-input/
├── src/
│   ├── voice-input.js      ← ядро: Web Speech API + Whisper-фолбэк
│   ├── voice-input.d.ts    ← типы для TypeScript
│   ├── voice-input.css     ← стили компонента
│   └── VoiceInput.jsx      ← React-компонент + хук useVoiceInput
├── demo/
│   ├── index.html          ← живая демо-страница (запускается без сборки)
│   └── serve.mjs           ← статический сервер для демо
├── server/
│   └── whisper-proxy.py    ← опциональный прокси к OpenAI Whisper API
├── tests/
│   └── voice-input.test.js ← 13 тестов (node:test)
├── package.json
└── README.md
```

## 🚀 Быстрый старт

### 1. Демо за 10 секунд

```bash
cd voice-input
npm run demo          # node demo/serve.mjs
# откройте http://localhost:8080/demo/
```

Сервер слушает и `localhost` (IPv6 `::1`), и `127.0.0.1`. Если порт 8080 занят —
он автоматически возьмёт следующий свободный и напишет актуальный адрес.

Или без Node:

```bash
cd voice-input
python3 -m http.server 8080
# откройте http://localhost:8080/demo/
```

### 2. Вообще без сервера — один файл

`standalone.html` — это демо, в котором ядро и стили уже включены внутрь.
Работает без npm, без сервера и без интернета:

```bash
# просто откройте файл в браузере (двойной клик или перетащите)
open voice-input/standalone.html        # macOS
xdg-open voice-input/standalone.html    # Linux
start voice-input\standalone.html       # Windows
```

Пересобрать после изменений: `node demo/build-standalone.mjs`.

> Микрофон работает только в безопасном контексте: `https://` или `http://localhost`.
> Если открываете через IP/домен без HTTPS — браузер заблокирует микрофон.

### 2. Использование без сборки (обычный `<script>`)

```html
<script type="module">
  import { VoiceInput } from './voice-input/src/voice-input.js'

  const vi = new VoiceInput({
    lang: 'ru-RU',
    onResult: ({ transcript, interim, isFinal }) => {
      console.log(transcript, interim)
    },
    onError: (e) => console.error(e.code, e.message),
  })

  document.getElementById('btn').addEventListener('click', () => vi.toggle())
</script>
```

### 3. React

```jsx
import { VoiceInput } from './voice-input/src/VoiceInput.jsx'

export default function App() {
  return <VoiceInput lang="ru-RU" onResult={(r) => console.log(r.transcript)} />
}
```

Только хук:

```jsx
import { useVoiceInput } from './voice-input/src/VoiceInput.jsx'

const { transcript, interim, isListening, toggle, reset } = useVoiceInput({ lang: 'ru-RU' })
```

### 4. npm-пакет

```bash
npm install /path/to/voice-input
```

```js
import { VoiceInput } from 'jarvis-voice-input'
import { VoiceInput as VoiceInputReact } from 'jarvis-voice-input/react'
```

## 🧠 Как это работает

Модуль автоматически выбирает доступный движок:

| Приоритет | Движок | Нужен ключ/сервер | Где работает |
|---|---|---|---|
| 1 | **Web Speech API** (`SpeechRecognition`) | нет | Chrome, Edge, Safari 14.1+, Opera |
| 2 | **Офлайн Whisper** (`LocalWhisperInput`) | нет (модель с HF, один раз) | **везде, включая Brave и Firefox** |
| 3 | **Whisper** через `whisperEndpoint` | да (OpenAI или свой) | везде, где есть `getUserMedia` + `MediaRecorder` |

- `continuous: true` — распознавание не обрывается на паузах, перезапускается автоматически.
- `interimResults: true` — текст появляется «на лету», до финального результата.
- Ошибки микрофона/сети переведены на русский язык и приходят в `onError`.

## 🦁 Brave и другие браузеры без Google-бэкенда

**Важно:** Brave (а также Vivaldi, Opera и Chromium из некоторых дистрибутивов)
отдают `webkitSpeechRecognition`, но **отключают речевой сервис Google**, поэтому
распознавание всегда падает с ошибкой `network`. Это не ваш интернет и не наш код —
см. [brave/brave-browser#2802](https://github.com/brave/brave-browser/issues/2802).

Решения:
1. Открыть демо в **Chrome / Edge / Safari** — работает сразу.
2. В Brave выбрать движок **«Офлайн Whisper»** — распознавание происходит в браузере,
   без Google и без сервера. Модель (~75 МБ) скачивается один раз и кэшируется.

Модуль сам определяет Brave и при ошибке `network` показывает понятную подсказку
(`voice-input/src/voice-input.js` → `brave-network`).

## 📡 Whisper-фолбэк

Если `SpeechRecognition` нет (Firefox, старые браузеры), а `whisperEndpoint` задан —
модуль записывает аудио через `MediaRecorder` и отправляет его на ваш Whisper-сервер
(OpenAI-совместимый эндпоинт `POST /v1/audio/transcriptions`).

```js
const vi = new VoiceInput({
  lang: 'ru-RU',
  whisperEndpoint: 'http://localhost:9000/v1/audio/transcriptions',
  whisperApiKey: 'sk-...',        // опционально, уйдёт в Authorization: Bearer
  whisperModel: 'whisper-1',
})
```

Готовый прокси к OpenAI (только стандартная библиотека Python):

```bash
OPENAI_API_KEY=sk-... python3 server/whisper-proxy.py
# Whisper-прокси: http://localhost:9000/v1/audio/transcriptions
```

Прокси принимает `multipart/form-data` с полем `file` и проксирует в `WHISPER_UPSTREAM`
(по умолчанию `https://api.openai.com/v1/audio/transcriptions`).

## 🧊 Офлайн Whisper (в браузере)

`src/local-whisper.js` — распознавание без Google и без сервера, прямо в браузере
(Transformers.js + модель `Xenova/whisper-tiny`, кэш в IndexedDB). Интерфейс совместим
с `VoiceInput`: `start() / stop() / toggle() / reset() / destroy()`, `onResult`,
`onStateChange`, `onError`, `onStart`, `onEnd`.

```js
import { LocalWhisperInput } from './voice-input/src/local-whisper.js'

const stt = new LocalWhisperInput({ lang: 'ru' })
await stt.start()   // первый запуск подгружает модель
stt.stop()          // останавливает запись и возвращает текст в onResult
```

- Формат «нажал — говоришь — отпустил»: `start()` включает запись, `stop()` транскрибирует.
- Прогресс загрузки модели приходит в `onProgress({ status, progress })`.
- `lang` — код (`ru`, `en`, `uk`, ...); если `autoLanguage: true` (по умолчанию),
  язык определяется автоматически.
- Передаётся WAV (16 бит PCM), поэтому не зависит от поддержки кодеков браузером.

## 📖 API ядра

```ts
new VoiceInput({
  lang?: string                 // 'ru-RU' | 'en-US' | ...
  continuous?: boolean          // true
  interimResults?: boolean      // true
  maxAlternatives?: number      // 1
  whisperEndpoint?: string
  whisperApiKey?: string
  whisperModel?: string         // 'whisper-1'
  onResult?: (r) => void        // { transcript, interim, isFinal, confidence }
  onStateChange?: (s) => void   // 'idle' | 'listening' | 'processing' | 'error'
  onError?: (e) => void         // { code, message }
  onStart?: () => void
  onEnd?: () => void
})
```

Методы: `start()`, `stop()`, `toggle()`, `reset()`, `destroy()`.
Свойства: `state`, `transcript`, `interim`, `error`, `isListening`, `mode`, `lang`.
Статический: `VoiceInput.isSupported()` → `{ speechRecognition, mediaRecorder, getUserMedia, supported }`.

React-хук `useVoiceInput(options)` возвращает `{ transcript, interim, state, isListening,
isSupported, supportDetails, error, start, stop, toggle, reset }`.

## ✅ Тесты

```bash
cd voice-input
npm test
# 21 pass / 0 fail
```

Тесты покрывают: поддержку API, настройки, старт/стоп, склейку финального текста,
промежуточные результаты, `no-speech` в continuous-режиме, ошибки микрофона,
Whisper-режим (успех и HTTP-ошибка), а также WAV-кодер и офлайн-движок.

## 🔧 Частые проблемы

| Симптом | Решение |
|---|---|
| Микрофон не включается | Откройте через `https://` или `localhost`; проверьте разрешение в браузере |
| «не поддерживается» | Используйте Chrome/Edge/Safari или подключите Whisper |
| `network` в Brave | Так задумано в Brave: у неё отключён речевой сервис Google. Откройте Chrome/Edge или выберите «Офлайн Whisper» |
| Ошибка загрузки модели | Проверьте доступ к `huggingface.co` и `cdn.jsdelivr.net` |
| Нет промежуточного текста | Укажите `interimResults: true` |
| Whisper не отвечает | Проверьте `whisperEndpoint` и CORS; прокси уже отдаёт `Access-Control-Allow-Origin: *` |
| Распознавание обрывается | Так ведёт себя браузер на паузе; модуль перезапускает распознавание сам |

## 📄 Лицензия

MIT. Сделано в стиле JARVIS. 🚀
