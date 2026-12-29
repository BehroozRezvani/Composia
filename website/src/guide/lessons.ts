import { foundations } from './foundations.ts'
import { windows } from './windows.ts'
import { tree } from './tree.ts'
import { controls } from './controls.ts'
import { lists } from './lists.ts'
import { graphics } from './graphics.ts'

const topics = { foundations, windows, tree, controls, lists, graphics }
export const lessons = Object.values(topics).flat()
export const topicById = new Map(
  Object.entries(topics).flatMap(([topic, items]) => items.map(({ id }) => [id, topic] as const)),
)
