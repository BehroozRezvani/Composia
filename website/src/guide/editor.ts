import { escapeHtml, type Field, type Lesson } from './model'

function control(field: Field, i: number, inline: boolean, values: string[]) {
  const value = escapeHtml(values[i])
  const name = escapeHtml(
    field.label + (inline ? ' in code' : '') + (field.unit ? ' (' + field.unit + ')' : ''),
  )
  const attrs = `aria-label="${name}" data-${inline ? 'value' : 'slider'}="${i}"`
  if (field.choices)
    return `<select ${attrs}>${field.choices.map((s) => `<option ${s === values[i] ? 'selected' : ''}>${escapeHtml(s)}</option>`).join('')}</select>`
  if (field.type === 'color')
    return inline
      ? `0x<input type="text" ${attrs} maxlength="6" required pattern="[0-9a-fA-F]{6}" value="${value.slice(1).toUpperCase()}" style="--digits:6ch">`
      : `<input type="color" ${attrs} value="${value}">`
  if (field.type === 'text') {
    const input = `<input type="text" ${attrs} value="${value}" maxlength="64" spellcheck="false" style="--digits:${Math.min(22, Math.max(5, value.length))}ch">`
    return inline ? 'L"' + input + '"' : input
  }
  return `<input type="${inline ? 'number' : 'range'}" ${attrs} min="${field.min}" max="${field.max}" required value="${value}" step="1" style="--digits:${Math.max(String(field.min).length, String(field.max).length)}ch">`
}

export function editorMarkup(lesson: Lesson, values: string[]) {
  const source = lesson.code
    .split('\n')
    .map((line) => {
      const tokens = line.split(
        /(\$\d+|\/\/.*|\b(?:const|constexpr|auto|for|if|else|return|class|int|unsigned|float|double|bool|void|true|false)\b|\b(?:0x[\dA-F]+|\d+(?:\.\d+f)?)\b|\b\w+(?=\())/g,
      )
      return (
        '<div class="lesson-line">' +
        tokens
          .map((s, k) => {
            if (k % 2 === 0) return escapeHtml(s)
            if (s.startsWith('$')) {
              const i = Number(s.slice(1))
              return control(lesson.fields[i], i, true, values)
            }
            const kind = s.startsWith('//')
              ? 'comment'
              : /^\d/.test(s)
                ? 'literal'
                : tokens[k + 1]?.startsWith('(')
                  ? 'call'
                  : 'keyword'
            return `<span class="${kind}">${escapeHtml(s)}</span>`
          })
          .join('') +
        '</div>'
      )
    })
    .join('')
  const controls = lesson.fields
    .map(
      (field, i) =>
        `<label class="field-${field.type}">${escapeHtml(field.label)}${control(field, i, false, values)}<span>${field.type === 'number' || field.type === 'color' ? (values[i] + ' ' + (field.unit ?? '')).trim() : ''}</span></label>`,
    )
    .join('')
  return { source, controls }
}
