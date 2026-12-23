"""Do train.py and the programs agree on what a network says? Writes random networks to a strategy file,
and compares the answers of src/network.hpp with those of PyTorch."""
import os, subprocess, sys, tempfile
import numpy as np
import torch

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))
import train

torch.manual_seed(1)
nets = {cards: train.ValueNet(cards) for cards in train.CARDS}
worst = 0
with tempfile.TemporaryDirectory() as folder:
    strategy, questions = os.path.join(folder, 'strategy.bin'), os.path.join(folder, 'questions')
    train.write(strategy, [train.packed(nets)])
    for cards, net in nets.items():
        s = np.zeros(200, train.LESSON)
        s['cards'], s['faceUp'], s['coins'] = cards, np.random.randint(train.FACE_UP[sum(cards)], size=200), np.random.randint(train.COINS, size=(200, 2))
        for p in (0, 1):
            s['chance'][:, p, :train.HANDS[cards[p]]] = np.random.dirichlet(np.ones(train.HANDS[cards[p]]), 200)
        s.tofile(questions)
        state, chance, _ = train.lessons([questions], cards, 'cpu')
        out = subprocess.run([os.path.join(HERE, '..', 'build', 'test_network'), strategy, questions], capture_output=True, text=True).stdout
        y = torch.tensor([[float(x) for x in line.split()] for line in out.splitlines()])
        y -= (chance * y).sum(1, keepdim=True) / 2
        worst = max(worst, (net(state, chance) - y).abs().max().item())
print(f'largest difference between the answers of both programs: {worst:.4f} {"ok" if worst < 0.02 else "WRONG"}')
sys.exit(worst >= 0.02)
