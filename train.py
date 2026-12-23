# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "torch>=2.3"]
# ///
"""Learn to play two-player Coup from nothing.

    make
    python3 train.py runs/a             # or: uv run train.py runs/a

Every round has three steps:

  1. An exploiter plays against the current strategy, to find out where it needs to be better (from
     the last phase on).
  2. Self-play searches many positions, and notes what every hand was worth in them.
  3. The value networks learn to predict that, from the last few rounds.

It starts with the end of the game (one card each), goes on to three cards and then to whole games, so
that each search can rely on what the networks have learned about the turns after it.

The result is runs/a/strategy.bin. It takes about three hours on two cores of an Intel server. A run
that was stopped goes on where it left off. Networks from separate runs make different mistakes, so
their average can be stronger than each of them:

    python3 train.py --join joined.bin runs/a runs/b runs/c
"""
import argparse, os, struct, subprocess, time
from concurrent.futures import ThreadPoolExecutor
import numpy as np
import torch
from torch import nn

HERE = os.path.dirname(os.path.abspath(__file__))
COINS = 13                                           # nobody can hold more than 12
CARDS = [(1, 1), (1, 2), (2, 1), (2, 2)]             # cards left: player to act, other player
HANDS = {1: 5, 2: 15}                                # number of possible hands
FACE_UP = {4: 1, 3: 5, 2: 15}                        # sets of face-up cards, by hidden cards
LESSON = np.dtype([('cards', 'u1', 2), ('faceUp', 'u1'), ('coins', 'u1', 2), ('unused', 'u1', 3), ('chance', 'f4', (2, 15)), ('value', 'f4', (2, 15))])

# Rounds; positions to search in each, with four, three and two hidden cards; steps of learning, and from
# the lessons of how many rounds; whether an exploiter helps. At first, lessons are soon out of date.
PHASES = [
    (16, (0, 0, 60_000), 1000, 1, False),           # one card each
    (4, (0, 0, 60_000), 3000, 3, False),
    (12, (0, 40_000, 60_000), 1000, 1, False),      # two cards against one
    (4, (0, 40_000, 60_000), 3000, 3, False),
    (12, (30_000, 30_000, 60_000), 1000, 1, False), # whole games
    (4, (40_000, 40_000, 60_000), 3000, 3, False),
    (18, (40_000, 60_000, 60_000), 3000, 3, True),
    (2, (40_000, 60_000, 60_000), 8000, 6, True),
]
KEEP = 6                                             # rounds for which lessons are kept

# Intel's matrix instructions (AMX) work on 16-bit floats. Elsewhere those are no faster than the usual ones.
AMX = os.path.exists('/proc/cpuinfo') and 'amx_bf16' in open('/proc/cpuinfo').read()


# ---------- the value network ----------

class ValueNet(nn.Module):
    """What is every hand worth, given how likely all of them are, the coins and the face-up cards?"""

    def __init__(self, cards, width=256, layers=3):
        super().__init__()
        self.mine = HANDS[cards[0]]
        hands, sets = self.mine + HANDS[cards[1]], FACE_UP[sum(cards)]
        # every public state has a vector of its own, plus shared ones for the coins and face-up cards
        self.state = nn.Parameter(0.1 * torch.randn(sets * COINS * COINS, width))
        self.coins = nn.Parameter(0.3 * torch.randn(2, COINS, width))
        self.faceUp = nn.Parameter((0.3 if sets > 1 else 0) * torch.randn(sets, width))
        self.first = nn.Linear(hands, width)
        self.hidden = nn.ModuleList(nn.Linear(width, width) for _ in range(layers - 1))
        self.last = nn.Linear(width, hands)
        for f in (self.first, *self.hidden, self.last):
            nn.init.normal_(f.weight, std=(2 / f.in_features) ** 0.5 * (0.1 if f is self.last else 1))
            nn.init.zeros_(f.bias)

    def states(self):
        shared = self.faceUp[:, None, None] + self.coins[0][:, None] + self.coins[1]
        return self.state + shared.flatten(0, 2)

    def forward(self, state, chance):
        x = torch.relu(self.first(4 * chance) + nn.functional.embedding(state, self.states()))
        for f in self.hidden:
            x = torch.relu(f(x))
        y = self.last(x).float()
        return y - (chance * y).sum(1, keepdim=True) / 2  # what one player expects to win, the other expects to lose


def lessons(files, cards, device):
    """Public state, chance and value of all hands, for the positions with these numbers of cards."""
    a, b = HANDS[cards[0]], HANDS[cards[1]]
    parts = []
    for f in files:
        s = np.fromfile(f, LESSON)
        s = s[(s['cards'] == cards).all(1)]
        state = (s['faceUp'].astype('i8') * COINS + s['coins'][:, 0]) * COINS + s['coins'][:, 1]
        parts.append((state, *(np.concatenate([s[k][:, 0, :a], s[k][:, 1, :b]], 1) for k in ('chance', 'value'))))
    return [torch.from_numpy(np.concatenate(x)).to(device) for x in zip(*parts)]


def fit(net, data, steps, new, seed=0, batch=1024):
    """Improve the network. Returns the average of its weights near the end."""
    state, chance, value = data
    many = torch.tensor([net.mine] * net.mine + [chance.shape[1] - net.mine] * (chance.shape[1] - net.mine), device=chance.device)
    weight = 0.4 + 0.6 * (chance * many).clamp(max=3)  # likely hands count more
    # The Muon optimizer for the square matrices, Adam for everything else
    square = [f.weight for f in net.hidden]
    momentum = [torch.zeros_like(p) for p in square]
    adam = torch.optim.Adam([p for p in net.parameters() if all(p is not q for q in square)], eps=1e-7, fused=True)
    average = torch.optim.swa_utils.AveragedModel(net, multi_avg_fn=torch.optim.swa_utils.get_ema_multi_avg_fn(0.995))
    order = torch.Generator(chance.device).manual_seed(seed)
    k = 0
    while k < steps:
        for i in torch.randperm(len(state), generator=order, device=chance.device).split(batch)[:steps - k]:
            rate = min(1, (k + 1) / 200) * (0.5 + 0.5 * np.cos(np.pi * k / steps)) + 1e-3
            adam.param_groups[0]['lr'] = rate * (1.5e-3 if new else 7e-4)
            with torch.autocast(chance.device.type, torch.bfloat16, enabled=AMX and chance.device.type == 'cpu'):
                error = 4 * (net(state[i], chance[i]) - value[i])
                # The value of the whole position is known much better than each hand's share in it, and
                # it is what an opponent can exploit, so it counts extra.
                whole = 4 * (error * chance[i])[:, :net.mine].sum(1)
                loss = (weight[i] * huber(error)).mean() + 0.25 * huber(whole).mean()
                net.zero_grad()
                loss.backward()
                adam.step()
                with torch.no_grad():
                    for p, m in zip(square, momentum):
                        m.lerp_(p.grad, 0.1)
                        p -= rate * (0.05 if new else 0.02) * orthogonal(torch.lerp(p.grad, m, 0.9))
            average.update_parameters(net)
            k += 1
    return average.module


def orthogonal(x):
    """Roughly the nearest orthogonal matrix, by Newton-Schulz iteration."""
    x = x / x.norm()
    for _ in range(5):
        a = x @ x.T
        b = a @ x
        x = 3.4445 * x - 4.7750 * b + 2.0315 * (a @ b)
    return x


def huber(e):
    return torch.where(e.abs() < 1, 0.5 * e * e, e.abs() - 0.5)


@torch.no_grad()
def errors(net, data):
    """Average error per hand, weighted by how likely it is, and in the value of the whole position."""
    state, chance, value = data
    e = torch.cat([net(s, c) - v for s, c, v in zip(state.split(4096), chance.split(4096), value.split(4096))])
    return (chance * e.abs()).sum(1).mean().item() / 2, (chance * e)[:, :net.mine].sum(1).abs().mean().item()


# ---------- strategy files (read by src/network.hpp) ----------

def rows(m, kind):
    """Every row as a scale and whole numbers of this kind."""
    m = m.detach().float().cpu().numpy()
    scale = np.maximum(np.abs(m).max(1), 1e-12) / np.iinfo(kind).max
    out = np.empty(len(m), [('scale', '<f4'), ('x', kind, m.shape[1])])
    out['scale'], out['x'] = scale, np.rint(m / scale[:, None])
    return out.tobytes()


def packed(nets):
    out = b''
    for cards in CARDS:
        net = nets.get(cards)
        out += bytes([net is not None])
        if net is None:
            continue
        out += struct.pack('<2i', net.state.shape[1], len(net.hidden) + 1) + rows(net.states(), 'i1')
        for f in (net.first, *net.hidden, net.last):
            out += rows(f.weight.T * (4 if f is net.first else 1), '<i2') + f.bias.detach().float().cpu().numpy().tobytes()
    return out


def write(path, sets):
    with open(path + '.part', 'wb') as f:
        f.write(b'COUP' + struct.pack('<i', len(sets)) + b''.join(sets))
    os.replace(path + '.part', path)


# ---------- training ----------

def run(program, *args):
    r = subprocess.run([os.path.join(HERE, 'build', program), *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f'{program} failed: {r.stdout}{r.stderr}')
    return r.stdout.strip()


def learn(nets, recent, positions, steps, remember, seed, device):
    """Improve all networks for which there are lessons, side by side."""
    most = 4 if positions[0] else 3 if positions[1] else 2

    def one(cards):
        # Values with few cards left don't depend on what the networks for more cards have learned since.
        data = lessons(recent(remember if sum(cards) == most else KEEP), cards, device)
        if len(data[0]) < 1000:
            return nets.get(cards), ''
        new = cards not in nets
        net = ValueNet(cards).to(device) if new else nets[cards]
        before = errors(net, data)
        net = fit(net, data, steps, new, seed)
        after = errors(net, data)
        return net, f'{cards[0]} against {cards[1]}: {len(data[0])} positions, error per hand {before[0]:.4f} -> {after[0]:.4f}, of the whole {before[1]:.4f} -> {after[1]:.4f}'

    torch.set_num_threads(max(1, os.cpu_count() // len(CARDS)))
    with ThreadPoolExecutor(min(len(CARDS), os.cpu_count())) as pool:
        done = list(pool.map(one, CARDS))
    nets.update({cards: net for cards, (net, _) in zip(CARDS, done) if net is not None})
    return '\n'.join(text for _, text in done if text)


def train(folder, seed, device):
    os.makedirs(folder, exist_ok=True)
    at = lambda name: os.path.join(folder, name)
    strategy, checkpoint = at('strategy.bin'), at('checkpoint.pt')
    nets, done = {}, 0
    if os.path.exists(checkpoint):  # go on where it stopped
        saved = torch.load(checkpoint, map_location=device)
        done = saved['round']
        for cards, weights in saved['nets'].items():
            nets[cards] = ValueNet(cards).to(device)
            nets[cards].load_state_dict(weights)
    rounds = [phase for n, *phase in PHASES for _ in range(n)]
    for number in range(done + 1, len(rounds) + 1):
        positions, steps, remember, exploiter = rounds[number - 1]
        recent = lambda kind, n: [at(f'{k}.{kind}') for k in range(number - n + 1, number + 1) if os.path.exists(at(f'{k}.{kind}'))]
        torch.manual_seed(1000 * seed + number)
        start = time.time()
        log = [f'round {number} of {len(rounds)}']
        given = []
        if exploiter:
            found = run('exploit', strategy, 1.5e-4, at(f'{number}.positions'))
            log.append('before: ' + found.splitlines()[-1])
            given = [at('positions')]
            with open(given[0], 'wb') as f:
                for name in recent('positions', KEEP):
                    f.write(open(name, 'rb').read())
        log.append(run('selfplay', strategy if nets else '-', at(f'{number}.lessons'), 1000 * seed + number, *positions, *given))
        middle = time.time()
        log.append(learn(nets, lambda n: recent('lessons', n), positions, steps, remember, number, device))
        write(strategy, [packed(nets)])
        torch.save({'round': number, 'nets': {c: n.state_dict() for c, n in nets.items()}}, checkpoint)
        for kind in ('lessons', 'positions'):
            if os.path.exists(at(f'{number - KEEP}.{kind}')):
                os.remove(at(f'{number - KEEP}.{kind}'))
        log.append(f'{middle - start:.0f} s of play, {time.time() - middle:.0f} s of learning')
        print('\n'.join(log).replace('\n', '\n  '), flush=True)
    print(run('exploit', strategy, 3e-4).splitlines()[-1])


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('folder', nargs='+', help='where to keep the run (with --join: the runs to average)')
    p.add_argument('--join', metavar='FILE', help='write one strategy that averages the networks of several runs')
    p.add_argument('--seed', type=int, help='default: made from the name of the folder')
    p.add_argument('--device', default='cuda' if torch.cuda.is_available() else 'cpu')
    a = p.parse_args()
    if a.join:
        write(a.join, [open(os.path.join(f, 'strategy.bin'), 'rb').read()[8:] for f in a.folder])
    else:
        train(a.folder[0], a.seed if a.seed is not None else sum(map(ord, os.path.basename(os.path.normpath(a.folder[0])))), a.device)
