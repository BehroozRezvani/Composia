// Developer tool only. Pack the pinned Natural Earth data into Atlas's Win32 resource.
import {createHash} from 'node:crypto'
import {readFile, writeFile} from 'node:fs/promises'

async function data(layer, sha) {
    const file = 'ne_50m_' + layer + '.geojson'
    const url = 'https://raw.githubusercontent.com/nvkelso/natural-earth-vector/v5.1.2/geojson/' + file
    const bytes = process.argv[2] ? await readFile(process.argv[2] + '/' + file)
        : Buffer.from(await (await fetch(url)).arrayBuffer())
    if (createHash('sha256').update(bytes).digest('hex') !== sha) throw Error('Unexpected data for ' + file)
    return JSON.parse(bytes).features
}

const countries = await data('admin_0_countries', '3e458fc036ad0a66411f2c1e6cac49c5d7bfb81cb1123bc513b22511a2b7fdeb')
const lakes = await data('lakes', 'd350b75978b26fe839b797c2c529b2fb8f47fb3983c03f4964e36d5df9378a52')
const cities = await data('populated_places_simple', '8e70756b39fae9bcdc1e332bfc510c024c5edd3a13203ffd20092ee37b61d978')

const bytes = []
function word(n) {
    if (!Number.isInteger(n) || n < 0 || n > 65535) throw Error('Invalid word ' + n)
    bytes.push(n & 255, n >> 8)
}
function point([longitude, latitude]) {
    word(Math.round((longitude + 180) * 65535 / 360))
    word(Math.round((90 - latitude) * 65535 / 180))
}
function label(name) {
    word(name.length)
    bytes.push(...Buffer.from(name, 'utf16le'))
}

for (const layer of [countries, lakes]) {
    word(layer.length)
    for (const {geometry: g} of layer) {
        const rings = g.type === 'Polygon' ? g.coordinates : g.coordinates.flat()
        word(rings.length)
        for (const ring of rings) {
            word(ring.length - 1)
            for (const p of ring.slice(0, -1)) point(p)
        }
    }
}

word(countries.length + cities.length)
for (const {properties: p} of countries) {
    point([p.LABEL_X, p.LABEL_Y])
    word(p.LABELRANK)
    label(p.NAME_LONG)
    label('')
}
for (const {properties: p, geometry: g} of cities) {
    point(g.coordinates)
    word(p.scalerank)
    label(p.name)
    label(p.adm0name || 'City')
}
await writeFile(new URL('earth.bin', import.meta.url), Buffer.from(bytes))
