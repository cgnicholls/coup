// The page: shows the state of the game, and asks the player for choices. The agent runs in worker.js.
const $ = q => document.querySelector(q);
const wait = ms => new Promise(done => setTimeout(done, ms));
const store = {  // a few things to remember between visits
  get(key, otherwise) { try { return JSON.parse(localStorage.getItem('coup.' + key)) ?? otherwise; } catch { return otherwise; } },
  set(key, value) { try { localStorage.setItem('coup.' + key, JSON.stringify(value)); } catch {} },
};

// ---------- the five roles ----------
const ROLE = [
  { name: 'Duke', color: '#6b4aa3', does: 'Tax: take 3 coins. Blocks Foreign Aid.' },
  { name: 'Assassin', color: '#5f6b78', does: 'Assassinate: pay 3 coins, your opponent loses a card. Contessa blocks it.' },
  { name: 'Captain', color: '#2f80c2', does: 'Steal: take 2 coins from your opponent. Blocks stealing.' },
  { name: 'Ambassador', color: '#d9932a', does: 'Exchange: draw 2 cards, keep the best, return 2. Blocks stealing.' },
  { name: 'Contessa', color: '#c13450', does: 'Blocks assassination.' },
];
const ART = [
  // Duke: coronet, beard, ermine
  `<path fill="#f6efe4" d="M8 124Q12 88 50 84Q88 88 92 124Z"/><path fill="#d5c8ba" d="M62 86Q88 90 92 124H70Z"/><path fill="#4b2f7d" d="M36 124L50 92L64 124Z"/><path stroke="#2a1218" stroke-width="3" stroke-linecap="round" d="M20 106v5M29 97v5M31 114v4M71 114v4M74 98v5M82 108v5"/><ellipse cx="50" cy="60" rx="17" ry="20" fill="#eab58f"/><path fill="#cc8f6d" d="M52 40Q67 44 67 60Q66 78 52 80Q60 62 52 40Z"/><path fill="#5b3622" d="M33 60Q34 98 50 98Q66 98 67 60Q62 72 50 71Q38 72 33 60Z"/><path fill="#8a5a3c" d="M42 71Q50 67 58 71Q50 76 42 71Z"/><path fill="#2a1218" d="M40 56h6v3h-6zM54 56h6v3h-6z"/><path fill="#efb83c" d="M30 46L27 23L39 35L50 17L61 35L73 23L70 46Q50 40 30 46Z"/><path fill="#b97e12" d="M50 17L61 35L73 23L70 46Q62 43 54 42Z"/><circle cx="50" cy="36" r="4" fill="#cf3a22"/>`,
  // Assassin: hood, shadowed face, dagger
  `<path fill="#1b1d25" d="M6 124Q8 84 28 66Q30 28 50 12Q70 28 72 66Q92 84 94 124Z"/><path fill="#31353f" d="M50 12Q70 28 72 66Q92 84 94 124H72Q74 70 50 12Z"/><path fill="#07080b" d="M34 62Q34 34 50 30Q66 34 66 62Q62 84 50 88Q38 84 34 62Z"/><path fill="#e9e3d4" d="M39 57Q44 54 48 59Q43 62 39 57ZM52 59Q56 54 61 57Q57 62 52 59Z"/><path fill="#a02a2a" d="M34 68Q50 76 66 68Q62 86 50 89Q38 86 34 68Z"/><path fill="#e6ecf0" d="M47 92h6v22l-3 9l-3-9z"/><path fill="#a9b5bd" d="M50 92h3v22l-3 9z"/><path fill="#efb83c" d="M39 88h22v5H39z"/><path fill="#7b4a22" d="M47.500 76h5v12h-5z"/><circle cx="50" cy="75" r="3.500" fill="#efb83c"/>`,
  // Captain: bicorne, moustache, epaulettes
  `<path fill="#173a63" d="M10 124Q12 90 50 86Q88 90 90 124Z"/><path fill="#0f2947" d="M62 88Q88 92 90 124H70Z"/><path fill="#f6efe4" d="M40 87L50 124L60 87Z"/><path stroke="#efb83c" stroke-width="2.500" d="M38 98h-8M39 107h-9M62 98h8M61 107h9"/><ellipse cx="19" cy="98" rx="12" ry="6" fill="#efb83c"/><ellipse cx="81" cy="98" rx="12" ry="6" fill="#b97e12"/><ellipse cx="50" cy="62" rx="17" ry="20" fill="#d99b74"/><path fill="#b9774f" d="M52 42Q67 46 67 62Q66 80 52 82Q60 64 52 42Z"/><path fill="#2a1218" d="M39 58h7v3h-7zM54 58h7v3h-7zM33 72Q41 65 50 70Q59 65 67 72Q58 78 50 73Q42 78 33 72Z"/><path fill="#0f2038" d="M14 50Q20 16 50 12Q80 16 86 50Q50 34 14 50Z"/><path fill="none" stroke="#efb83c" stroke-width="3" d="M15 48Q50 32 85 48"/><circle cx="50" cy="27" r="6.500" fill="#cf3a22"/><circle cx="50" cy="27" r="3" fill="#f6efe4"/>`,
  // Ambassador: feathered cap, ruff, sealed letter
  `<path fill="#23525a" d="M10 124Q12 92 50 86Q88 92 90 124Z"/><path fill="#17393f" d="M62 88Q88 92 90 124H70Z"/><path fill="#fffaf0" d="M24 88Q30 76 50 78Q70 76 76 88Q72 98 50 96Q28 98 24 88Z"/><path stroke="#d2c4b2" stroke-width="2" d="M34 80l-3 13M42 79l-2 16M50 79v17M58 79l2 16M66 80l3 13"/><ellipse cx="50" cy="58" rx="16" ry="19" fill="#8d5a3b"/><path fill="#6f432a" d="M52 40Q66 44 66 58Q65 74 52 77Q60 60 52 40Z"/><path fill="#1a0f0c" d="M40 55h6v3h-6zM54 55h6v3h-6zM42 66Q50 72 58 66Q50 80 42 66Z"/><path fill="#8c2438" d="M28 46Q28 24 52 24Q76 26 74 44Q52 36 28 46Z"/><path fill="#f6efe4" d="M66 32Q84 4 94 12Q92 34 70 40Z"/><path stroke="#cbbba6" stroke-width="2" d="M69 37Q80 24 91 14"/><g transform="rotate(-9 50 112)"><path fill="#fff4dc" d="M30 100h40v26H30z"/><path fill="none" stroke="#c9ae86" stroke-width="2" d="M30 100l20 14l20-14"/><circle cx="50" cy="114" r="5.500" fill="#cf3a22"/></g>`,
  // Contessa: swept hair, tiara, fan
  `<path fill="#7a1730" d="M12 124Q14 92 50 88Q86 92 88 124Z"/><path fill="#5b0f23" d="M62 90Q86 94 88 124H70Z"/><path fill="#3c1a14" d="M24 62Q14 14 50 12Q86 14 76 62Q78 84 64 88H36Q22 84 24 62Z"/><path fill="#5d2b1f" d="M30 40Q36 20 52 19Q40 28 38 48Z"/><path fill="#f0c3a2" d="M42 76h16v16q-8 7-16 0z"/><ellipse cx="50" cy="58" rx="16" ry="20" fill="#f4cbab"/><path fill="#d79f7f" d="M52 38Q66 42 66 58Q65 76 52 78Q60 60 52 38Z"/><path fill="#2a1218" d="M39 55Q43 51 47 55Q43 58 39 55ZM53 55Q57 51 61 55Q57 58 53 55Z"/><path fill="#b8213f" d="M45 69Q50 66 55 69Q50 74 45 69Z"/><path fill="none" stroke="#efb83c" stroke-width="3.500" d="M32 40Q50 26 68 40"/><circle cx="50" cy="30" r="4" fill="#fff4dc"/><circle cx="33" cy="70" r="3" fill="#efb83c"/><circle cx="67" cy="70" r="3" fill="#efb83c"/><path fill="#f7e3cf" d="M20 124Q14 96 32 88Q50 90 56 106L38 124Z"/><path stroke="#c13450" stroke-width="2.500" d="M36 122L20 104M36 122L26 93M36 122L36 89M36 122L46 94M36 122L54 103"/>`,
];
const face = r => r == null
  ? `<svg viewBox="0 0 100 140" role="img" aria-label="Face-down card"><rect width="100" height="140" rx="9" fill="#8c2438"/><path fill="#6f1a2c" d="M50 14L88 70L50 126L12 70Z"/><path fill="none" stroke="#e8ae34" stroke-width="3" d="M50 24L80 70L50 116L20 70Z"/><path fill="#e8ae34" d="M50 48L54 65L70 70L54 75L50 92L46 75L30 70L46 65Z"/><rect x="5" y="5" width="90" height="130" rx="6" fill="none" stroke="#e8ae34" stroke-width="2"/></svg>`
  : `<svg viewBox="0 0 100 140" role="img" aria-label="${ROLE[r].name}"><rect width="100" height="140" rx="9" fill="${ROLE[r].color}"/><circle cx="50" cy="56" r="44" fill="#fff" opacity=".17"/>${ART[r]}<path fill="#fff7ec" d="M0 122H100V131Q100 140 91 140H9Q0 140 0 131Z"/><text x="50" y="135.500" text-anchor="middle" font-size="${ROLE[r].name.length > 8 ? 14 : 16}" font-weight="800" font-family="Alegreya Sans,sans-serif" fill="#2a1218">${ROLE[r].name}</text></svg>`;
const card = (r, lost) => `<span class="card${lost ? ' lost' : ''}">${face(r)}</span>`;
const names = hand => hand.map(r => ROLE[r].name).join(' and ');

// ---------- the agent ----------
const worker = new Worker('worker.js'), waiting = new Map();
let calls = 0;
worker.onmessage = ({ data }) => {
  if (data.loaded) return void ($('#bar') && ($('#bar').value = data.loaded));
  const { done, failed } = waiting.get(data.id);
  waiting.delete(data.id);
  data.error ? failed(new Error(data.error)) : done(data.value);
};
const agent = (what, ...args) => new Promise((done, failed) => { waiting.set(++calls, { done, failed }); worker.postMessage({ id: calls, what, args }); });

// ---------- questions, as in src/turn.hpp ----------
const [ACTION, ON_AID, ON_TAX, ON_ASSASSINATE, ON_STEAL, ON_STEAL_PROVEN, ON_EXCHANGE, ON_BLOCK, LOSE, KEEP] = Array(10).keys();
const [INCOME, AID, COUP, TAX, ASSASSINATE, STEAL, EXCHANGE] = Array(7).keys();
const [DUKE, ASSASSIN, CAPTAIN, AMBASSADOR, CONTESSA] = Array(5).keys();

const PROMPT = {
  [ACTION]: s => s.coins[0] >= 10 ? 'You have 10 or more coins, so you must Coup' : 'Your turn: choose an action',
  [ON_AID]: () => 'The Mask wants Foreign Aid (+2)',
  [ON_TAX]: () => 'The Mask claims Duke to take 3 coins',
  [ON_ASSASSINATE]: () => 'The Mask claims Assassin and targets you',
  [ON_STEAL]: s => `The Mask claims Captain to steal ${Math.min(2, s.coins[0])}`,
  [ON_STEAL_PROVEN]: () => 'The Captain was real. Do you block the theft?',
  [ON_EXCHANGE]: () => 'The Mask claims Ambassador to exchange cards',
  [ON_BLOCK]: s => `The Mask claims ${ROLE[s.claim].name} to block it`,
  [LOSE]: () => 'Choose a card to turn face up',
  [KEEP]: () => 'Choose which cards to keep',
};
// The buttons for a question: option, title, explanation; `role` is what it claims to have.
function buttons(s) {
  const fight = [1, 'Challenge', 'Loser turns over a card', { fight: 1 }], coins = Math.min(2, s.coins[0]);
  const blocks = [[1, 'Block as Captain', 'Claim Captain', { role: CAPTAIN }], [2, 'Block as Ambassador', 'Claim Ambassador', { role: AMBASSADOR }]];
  const all = {
    [ACTION]: () => [
      [TAX, 'Tax', '+3 coins', { role: DUKE }], [STEAL, 'Steal', `Take ${Math.min(2, s.coins[1])}`, { role: CAPTAIN, no: 'Nothing to steal' }],
      [ASSASSINATE, 'Assassinate', 'Pay 3, hit a card', { role: ASSASSIN, no: 'Needs 3 coins' }], [EXCHANGE, 'Exchange', 'Redraw cards', { role: AMBASSADOR }],
      [AID, 'Foreign Aid', '+2, Duke can block'], [INCOME, 'Income', '+1, always safe'], [COUP, 'Coup', 'Pay 7, Mask loses a card, cannot be stopped', { no: 'Needs 7 coins', wide: 1 }]],
    [ON_AID]: () => [[0, 'Allow it', 'The Mask gains 2'], [1, 'Block', 'Claim Duke', { role: DUKE }]],
    [ON_TAX]: () => [[0, 'Allow it', 'The Mask gains 3'], fight],
    [ON_ASSASSINATE]: () => [[1, 'Block', 'Claim Contessa', { role: CONTESSA }], [2, 'Challenge', 'Risks two cards', { fight: 1 }], [0, 'Take the hit', 'Lose one card', { wide: 1, no: 'It is your last' }]],
    [ON_STEAL]: () => [...blocks, [0, 'Allow it', `Lose ${coins} coins`], [3, ...fight.slice(1)]],
    [ON_STEAL_PROVEN]: () => [...blocks, [0, 'Allow it', `Lose ${coins} coins`, { wide: 1 }]],
    [ON_EXCHANGE]: () => [[0, 'Allow it', 'The Mask picks new cards'], fight],
    [ON_BLOCK]: () => [[0, 'Accept', 'Nothing happens'], fight],
    [LOSE]: () => s.options.map(o => [o.a, `Lose ${ROLE[o.a].name}`, 'Turn it face up', { cards: [o.a] }]),
    [KEEP]: () => s.options.map(o => [o.a, 'Keep', names(o.keep), { cards: o.keep }]),
  }[s.question]();
  return all.map(([a, title, text, more = {}]) => {
    const option = s.options.find(o => o.a === a);
    return { a, title, text, ...more, ok: !!option, wins: option?.wins, holds: s.hand.includes(more.role) };
  });
}

// ---------- drawing ----------
let game = null, coachOn = store.get('coach', false), score = store.get('score', [0, 0]), answer = null;

function draw(s) {
  $('#foeN').textContent = s.coins[1];
  $('#myN').textContent = `${s.coins[0]} coin${s.coins[0] === 1 ? '' : 's'}`;
  $('#foeCards').innerHTML = (s.agentsHand ?? Array(s.cards[1]).fill(null)).map(r => card(r)).join('') + game.lost[1].map(r => card(r, 1)).join('');
  $('#myCards').innerHTML = s.hand.slice(0, 2 - game.lost[0].length).map(r => card(r)).join('') + game.lost[0].map(r => card(r, 1)).join('');
  $('#talk').innerHTML = game.log.slice(-3).map(line => `<p>${line}</p>`).join('');
  $('#score').textContent = `${score[0]} : ${score[1]}`;
  $('#coachBtn').setAttribute('aria-pressed', coachOn);
  const best = Math.max(...(s.options ?? []).map(o => o.wins ?? -1));
  $('#wins').innerHTML = coachOn && best >= 0 ? `<b>${Math.round(best * 100)}%</b> chance to win` : '';
  $('#coachRow').hidden = !(coachOn && s.agentHolds);
  if (s.agentHolds) $('#bel').innerHTML = s.agentHolds.map((p, r) => `<div><i style="--h:${(p * 100).toFixed(0)}%;--c:${ROLE[r].color}"></i>${Math.round(p * 100)}%<small>${ROLE[r].name}</small></div>`).join('');
}
function say(prompt, options = '') {
  $('#prompt').textContent = prompt;
  $('#opts').innerHTML = options;
}
function offer(s) {
  const all = buttons(s), show = coachOn && s.options.every(o => o.wins >= 0), top = Math.max(...s.options.map(o => o.wins));
  say(PROMPT[s.question](s), all.map(o => {
    const wins = show && o.ok ? o.wins : null, tag = o.role == null ? '' : o.holds ? '<span class="hold"> · you hold it</span>' : '<span class="bluff"> · bluff</span>';
    const kind = [o.wide && 'wide', o.fight && 'fight', o.cards && 'pair', wins > top - .004 && 'top'].filter(Boolean).join(' ');
    return `<button data-a="${o.a}" class="${kind}" ${o.ok ? '' : 'disabled'} style="--w:${(wins ?? 0) * 100}%">${o.cards ? `<span>${o.cards.map(r => card(r)).join('')}</span>` : ''}<b>${o.title}</b>${wins == null ? '<span></span>' : `<em>${Math.round(wins * 100)}%</em>`}<small>${o.ok || !o.no ? o.text + tag : o.no}</small></button>`;
  }).join(''));
}
$('#opts').addEventListener('click', e => {
  const button = e.target.closest('button');
  if (!button || button.disabled || !answer) return;
  answer(+button.dataset.a);
  answer = null;
});
$('#coachBtn').addEventListener('click', () => {
  coachOn = !coachOn;
  store.set('coach', coachOn);
  if (!game) return;
  draw(game.state);
  if (answer && game.state.options) offer(game.state);
});

// What happened, in words: option a was chosen in state s, and led to `next`.
function tell(s, a, next) {
  const mine = s.toChoose === 0, who = mine ? 'You' : 'The Mask', verb = (you, it) => `${who} ${mine ? you : it}`, them = mine ? s.coins[1] : s.coins[0];
  const claim = (role, why) => `${verb('claim', 'claims')} ${ROLE[role].name} ${why}`;
  if (next.truth >= 0) {
    const role = ROLE[s.claim].name;
    return `${verb('challenge', 'challenges')}. ` + (next.truth ? `${role} was real: shown, shuffled back and replaced` : `It was a bluff, no ${role}`);
  }
  switch (s.question) {
    case ACTION: return [`${verb('take', 'takes')} 1 coin`, `${verb('ask', 'asks')} for Foreign Aid`, `${verb('pay', 'pays')} 7 coins: Coup!`, claim(DUKE, 'to take 3 coins'),
      claim(ASSASSIN, `and ${mine ? 'target the Mask' : 'targets you'}`), claim(CAPTAIN, `to steal ${Math.min(2, them)}`), claim(AMBASSADOR, 'to exchange')][a];
    case LOSE: return `${verb('lose', 'loses')} the ${ROLE[a].name}`;
    case KEEP: return `${verb('swap', 'swaps')} cards with the deck`;
    case ON_BLOCK: return `${verb('accept', 'accepts')} the block`;
    case ON_AID: if (a) return claim(DUKE, 'to block'); break;
    case ON_ASSASSINATE: return a ? claim(CONTESSA, 'to block') : `${verb('take', 'takes')} the hit`;
    case ON_STEAL:
    case ON_STEAL_PROVEN: if (a) return claim(a === 1 ? CAPTAIN : AMBASSADOR, 'to block');
  }
  return `${verb('allow', 'allows')} it`;
}

// ---------- the game ----------
const SHORT = [100, 100, 200];  // rounds of search on slow devices, instead of 200, 200 and 400
let slow = 0;

async function play() {
  for (let seat = store.get('seat', 0); ; seat = 1 - seat) {  // you take turns to move first
    store.set('seat', 1 - seat);
    let s = await agent('newGame', seat, ...crypto.getRandomValues(new Uint32Array(2)));
    game = { state: s, log: [seat ? 'The Mask starts with 1 coin, you have 2' : 'You start with 1 coin, the Mask has 2'], lost: [[], []], choices: [] };
    while (s.winner < 0) {
      $('#scene').classList.add('think');
      draw(s);
      say('The Mask is thinking');
      const start = performance.now();
      s = await agent('think');
      if (performance.now() - start > 2500 && ++slow === 2) agent('setRounds', ...SHORT);
      $('#scene').classList.remove('think');
      if (s.mover === 1) await wait(500);
      while (s.winner < 0 && !s.turnOver) {
        game.state = s;
        draw(s);
        let a;
        if (s.toChoose === 0) {
          offer(s);
          a = s.question === LOSE && s.options.length === 1 ? (await wait(700), s.options[0].a) : await new Promise(done => answer = done);
          note(s, a);
          say('\u00a0');
        } else {
          say('The Mask decides');
          await wait(650);
          a = await agent('agentsChoice');
        }
        const next = await agent('choose', a);
        game.log.push(tell(s, a, next));
        if (s.question === LOSE) game.lost[s.toChoose].push(a);
        // whoever challenges an assassination wrongly has one card left, and can only save it with the Contessa
        if (next.question === ON_BLOCK && next.claim === CONTESSA && s.question === LOSE) game.log.push(`${s.toChoose ? 'The Mask' : 'You'} must claim Contessa to survive`);
        game.state = s = next;
        draw(s);
        await wait(s.truth >= 0 ? 1100 : 500);
      }
      if (s.winner < 0) game.state = s = await agent('nextTurn');
    }
    score[s.winner]++;
    store.set('score', score);
    draw(s);
    finish(s, seat);
    await new Promise(done => answer = done);
    scrollTo(0, 0);
  }
}
// Remember how much of the chance to win each choice gave up.
function note(s, a) {
  if (s.options.length < 2 || !s.options.every(o => o.wins >= 0)) return;
  const all = buttons(s), best = s.options.reduce((x, y) => y.wins > x.wins ? y : x), name = a => { const o = all.find(o => o.a === a); return o.cards ? `${o.title} ${s.question === KEEP ? o.text : ''}` : o.title; };
  game.choices.push({ turn: s.turn + 1, cost: 100 * (best.wins - s.options.find(o => o.a === a).wins), did: name(a), better: name(best.a) });
}
function finish(s, seat) {
  const total = game.choices.reduce((sum, c) => sum + c.cost, 0), worst = game.choices.filter(c => c.cost >= 1).sort((x, y) => y.cost - x.cost).slice(0, 3);
  say('', `<div id="review" class="wide"><p class="big">${s.winner ? 'The Mask wins' : 'You win'}</p>
<p>${game.choices.length ? `${total < 3 ? 'Near-perfect play: your' : 'Your'} choices gave up <b>${total.toFixed(1)} points</b> of winning chance in total.` : 'Over before you had a real choice.'}</p>
${worst.length ? `<ul>${worst.map(c => `<li>Turn ${c.turn}: <b>${c.did}</b> cost ${c.cost.toFixed(1)}. Better: ${c.better}.</li>`).join('')}</ul>` : ''}</div>
<button id="again" class="wide"><b>Play again</b><span></span><small>${seat ? 'You start' : 'The Mask starts'} next time</small></button>`);
  $('#again').scrollIntoView({ block: 'nearest' });
}

function route() {
  const rules = location.hash === '#rules';
  $('#play').classList.toggle('on', !rules);
  $('#rules').classList.toggle('on', rules);
  document.querySelectorAll('nav a').forEach(a => a.toggleAttribute('aria-current', a.hash === (rules ? '#rules' : '#play')));
}
addEventListener('hashchange', route);
route();
$('#roleList').innerHTML = ROLE.map((r, i) => `<li>${card(i)}<span><b>${r.name}.</b> ${r.does}</span></li>`).join('');
agent('load').then(play).catch(e => say('Something went wrong', `<p class="wide">${e.message}. Reload the page to try again.</p>`));
