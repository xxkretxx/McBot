// Local fake "rgmc.pl" for testing the bot: premium-style login (encryption + session hash check),
// compression, a proxy-like server switch, and the three GUIs from the screenshots.
const path = require('path')
const crypto = require('crypto')
const NM = path.join(__dirname, '../../research/node_modules')
const ygg = require(path.join(NM, 'yggdrasil'))

function mcHexDigest (serverId, secret, pub) {
  const h = crypto.createHash('sha1').update(serverId, 'ascii').update(secret).update(pub).digest()
  const neg = h.readInt8(0) < 0
  if (neg) {
    let carry = true
    for (let i = h.length - 1; i >= 0; i--) {
      h[i] = ~h[i] & 0xff
      if (carry) { h[i] = (h[i] + 1) & 0xff; carry = h[i] === 0 }
    }
  }
  const s = h.toString('hex').replace(/^0+/, '') || '0'
  return (neg ? '-' : '') + s
}

ygg.server = () => ({
  hasJoined (username, serverId, secret, pub, cb) {
    console.log('SERVER_HASH ' + mcHexDigest(serverId, secret, pub))
    cb(null, { id: '0123456789abcdef0123456789abcdef', name: username, properties: [] })
  }
})

const mc = require(path.join(NM, 'minecraft-protocol'))
const nbt = require(path.join(NM, 'prismarine-nbt'))
const states = mc.states
const NOCOMP = !!process.env.NOCOMP
const server = mc.createServer({
  'online-mode': true, version: '26.1', port: 25599, host: '127.0.0.1', hideErrors: false,
  beforeLogin (client) {
    if (!NOCOMP) return
    // like a server with compression turned off: never send "compress", never compress
    const w = client.write.bind(client)
    client.write = (n, p) => { if (n !== 'compress') w(n, p) }
    Object.defineProperty(client, 'compressionThreshold', { get () { return -1 }, set () {} })
  }
})
const mcData = require(path.join(NM, 'minecraft-data'))('26.1')
const lp = mcData.loginPacket
const itemId = (n) => mcData.itemsByName[n].id
const txt = (t) => nbt.comp({ text: nbt.string(t) })
const txtExtra = (t, extra) => nbt.comp({ text: nbt.string(t), extra: nbt.list(nbt.comp([{ text: nbt.string(extra), color: nbt.string('green') }])) })

function item (name, display, lore = [], extra = []) {
  const components = []
  if (display) components.push({ type: 'custom_name', data: typeof display === 'string' ? txt(display) : display })
  if (lore.length) components.push({ type: 'lore', data: lore.map(txt) })
  components.push(...extra)
  return { itemCount: 1, itemId: itemId(name), addedComponentCount: components.length, removedComponentCount: 0, components, removeComponents: [] }
}
const EMPTY = { itemCount: 0 }

function sendLogin (client) {
  client.write('login', {
    entityId: 1, isHardcore: false, worldNames: lp.worldNames, maxPlayers: 100, viewDistance: 2, simulationDistance: 2,
    reducedDebugInfo: false, enableRespawnScreen: true, doLimitedCrafting: false, worldState: lp.worldState, enforcesSecureChat: false
  })
  client.write('position', { teleportId: 1, x: 0.5, y: 65, z: 0.5, dx: 0, dy: 0, dz: 0, yaw: 90, pitch: 0, flags: {} })
}

let windowId = 0
function openWindow (client, type, title, slots) {
  windowId = (windowId % 100) + 1
  client.curWindow = windowId
  client.write('open_window', { windowId, inventoryType: type, windowTitle: txt(title) })
  const items = slots.concat(new Array(36).fill(EMPTY))
  client.write('window_items', { windowId, stateId: 7, items, carriedItem: EMPTY })
  return windowId
}

server.on('playerJoin', (client) => {
  console.log('JOIN ' + client.username + ' compression=' + client.compressionThreshold)
  client.stage = 'lobby'
  sendLogin(client)
  // A huge incompressible packet: the bot must skip it without running out of RAM.
  client.write('custom_payload', { channel: 'test:big', data: crypto.randomBytes(120000) })
  // a medium, compressible one (goes through inflate)
  client.write('custom_payload', { channel: 'test:mid', data: Buffer.alloc(30000, 7) })
  client.write('system_chat', { content: txtExtra('Witaj na ', 'RGMC (test)'), isActionBar: false })
  client.write('keep_alive', { keepAliveId: 42n })
  const ka = setInterval(() => client.write('keep_alive', { keepAliveId: BigInt(Date.now()) }), 3000)
  client.on('end', () => clearInterval(ka))
  let gotKa = 0
  client.on('keep_alive', () => { gotKa++ })
  client.on('player_loaded', () => console.log('PLAYER_LOADED'))
  client.on('held_item_slot', (p) => console.log('HELD ' + p.slotId))
  client.on('use_item', (p) => {
    console.log('USE_ITEM seq=' + p.sequence + ' stage=' + client.stage)
    if (client.stage !== 'lobby') return
    const s = new Array(54).fill(EMPTY)
    s[10] = item('stone_hoe', 'Survival 1.21 v3', ['Graczy: 120', 'Kliknij aby dolaczyc'])
    s[13] = item('red_bed', 'BedWars')
    s[15] = item('player_head', 'Twoj profil', [], [{ type: 'profile', data: { type: 'partial', name: 'Steve', uuid: undefined, properties: [], skinPatch: {} } }])
    s[49] = item('barrier', 'Zamknij')
    openWindow(client, 5, 'Wybór serwera', s)
  })
  client.on('chat_command', (p) => {
    console.log('COMMAND ' + p.command)
    if (p.command === 'dzialka praca' && client.stage === 'survival' && !client.guiFailedOnce) {
      // like the real server sometimes: only a chat line, no GUI
      client.guiFailedOnce = true
      client.write('system_chat', { content: txt('Oferty Pracy'), isActionBar: false })
      console.log('GUI_NOT_OPENED')
      return
    }
    if (p.command === 'dzialka praca' && client.stage === 'survival') {
      const s = new Array(36).fill(EMPTY)
      // lots of lore like on the real server -> window_items is > 32 KB after decompression
      const bigLore = (i) => [i % 2 ? 'Wolna' : 'Zajeta', 'Zarobek: ' + (i * 10) + '$'].concat(Array.from({ length: 30 }, (_, k) => 'Linijka opisu oferty pracy numer ' + k + ' - wymagania i nagrody'))
      for (let i = 0; i < 18; i++) s[i] = item(i % 2 ? 'lime_wool' : 'red_wool', 'Praca #' + (i + 1), bigLore(i))
      for (let i = 27; i < 36; i++) s[i] = item('gray_stained_glass_pane', ' ')
      s[31] = item('paper', 'Informacje')
      openWindow(client, 3, '⭐ Oferty Pracy', s)
      client.stage = 'jobs'
    }
  })
  client.on('window_click', (p) => {
    console.log('CLICK window=' + p.windowId + ' slot=' + p.slot + ' stateId=' + p.stateId + ' stage=' + client.stage)
    if (client.stage === 'lobby' && p.slot === 10) {
      client.stage = 'switching'
      client.write('close_window', { windowId: p.windowId })
      client.write('start_configuration', {})
      client.once('configuration_acknowledged', () => {
        client.state = states.CONFIGURATION
        console.log('RECONFIG')
        client.write('finish_configuration', {})
        client.once('finish_configuration', () => {
          client.state = states.PLAY
          client.stage = 'survival'
          sendLogin(client)
        })
      })
    } else if (client.stage === 'jobs' && !client.stoleOnce) {
      // simulate: somebody else was faster -> slot turns red, offers are shown again
      client.stoleOnce = true
      console.log('STOLEN_JOB ' + (p.slot + 1))
      const s = new Array(36).fill(EMPTY)
      for (let i = 0; i < 18; i++) s[i] = item(i % 2 && i !== p.slot ? 'lime_wool' : 'red_wool', 'Praca #' + (i + 1), [])
      openWindow(client, 3, '⭐ Oferty Pracy', s)
    } else if (client.stage === 'jobs') {
      console.log('PICKED_JOB ' + (p.slot + 1))
      const s = new Array(27).fill(EMPTY)
      s[0] = s[8] = s[18] = s[26] = item('purple_stained_glass_pane', ' ')
      s[9] = item('light_blue_stained_glass_pane', 'Anuluj')
      s[11] = item('lime_stained_glass_pane', '✔ Podejmij pracę', ['Kliknij aby zatrudnić się'])
      openWindow(client, 2, '✔ Potwierdzenie Pracy', s)
      client.stage = 'confirm'
    } else if (client.stage === 'confirm' && p.slot === 11) {
      client.write('close_window', { windowId: p.windowId })
      client.write('system_chat', { content: txt('Zatrudniłeś się! (keepalives: ' + gotKa + ')'), isActionBar: false })
      console.log('TEST_OK')
      setTimeout(() => process.exit(0), 1500)
    }
  })
})
server.on('listening', () => console.log('LISTENING'))
setTimeout(() => { console.log('SERVER_TIMEOUT'); process.exit(2) }, 90000)
