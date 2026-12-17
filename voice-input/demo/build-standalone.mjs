#!/usr/bin/env node
/**
 * Собирает самодостаточный standalone.html из demo/index.html + src/*.
 * В итоге один файл: без сервера, без npm, без интернета — просто открой в браузере.
 *
 * Запуск: node demo/build-standalone.mjs
 */
import { readFile, writeFile } from 'node:fs/promises'
import { fileURLToPath } from 'node:url'
import { join } from 'node:path'

const here = fileURLToPath(new URL('.', import.meta.url))
const root = join(here, '..')

const html = await readFile(join(here, 'index.html'), 'utf8')
// Важно: в комментариях ядра встречается "</script>" — экранируем,
// иначе он преждевременно закроет тег <script> и сломает HTML.
const core = (await readFile(join(root, 'src/voice-input.js'), 'utf8')).replace(
  /<\/script/gi,
  '<\\/script'
)
const css = await readFile(join(root, 'src/voice-input.css'), 'utf8')

let out = html

// 1. CSS → инлайн <style> перед </head>
out = out.replace('</head>', `<style>\n${css}\n</style>\n</head>`)

// 2. Убираем динамическую подгрузку CSS (она больше не нужна)
out = out.replace(
  /const style = document\.createElement\('link'\)\n\s*style\.rel = 'stylesheet'\n\s*style\.href = '\.\.\/src\/voice-input\.css'\n\s*document\.head\.appendChild\(style\)\n/,
  '/* CSS инлайн — отдельная загрузка не нужна */\n'
)

// 3. Убираем импорт ядра — оно инлайн в тот же <script type="module">
out = out.replace(
  /import \{ VoiceInput \} from '\.\.\/src\/voice-input\.js'\n/,
  '/* ядро voice-input.js инлайн ниже */\n'
)

// 4. Инлайним ядро в начало модуля
out = out.replace(
  /(<script type="module">)\n/,
  `$1\n/* ===== voice-input.js (инлайн) ===== */\n${core}\n/* ===== /voice-input.js ===== */\n`
)

// 5. Метка, что это автономная версия
out = out.replace(
  /<title>.*<\/title>/,
  '<title>JARVIS · Голосовой ввод (standalone)</title>'
)
out = out.replace(
  /Без зависимостей и без сервера/,
  'Автономная версия · без сервера и без интернета'
)

const target = join(root, 'standalone.html')
await writeFile(target, out, 'utf8')
console.log(`✅ ${target} (${out.length} байт)`)
console.log('   Открой файл двойным кликом или просто перетащи в браузер.')
