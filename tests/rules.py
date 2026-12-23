"""Is every turn worked out right? This plays turns at random with a simulation of its own, written from
the rules alone, and compares how they end with the chances in the tree (src/turn.hpp) and with the
games that the program plays (src/game.hpp)."""
import collections, itertools, os, random, subprocess, sys

DUKE, ASSASSIN, CAPTAIN, AMBASSADOR, CONTESSA = range(5)


def turn(rng, cards, coins):
    """One turn from a random deal, all choices at random. Returns how it ended."""
    deck = [role for role in range(5) for _ in range(3)]
    rng.shuffle(deck)
    hands = [[deck.pop() for _ in range(n)] for n in cards]
    for _ in range(4 - sum(cards)):
        deck.pop()  # face up already
    coins = list(coins)

    class Won(Exception):
        pass

    def lose(p):
        hands[p].remove(rng.choice(sorted(set(hands[p]))))
        if not hands[p]:
            raise Won(1 - p)

    def true(claimant, role):
        """The other player challenges. Returns whether the claim was true."""
        if role not in hands[claimant]:
            lose(claimant)
            return False
        hands[claimant].remove(role)
        deck.append(role)
        rng.shuffle(deck)
        hands[claimant].append(deck.pop())
        lose(1 - claimant)
        return True

    def blocked(role):
        """Player 1 claims this role to block. Does the block stand?"""
        return rng.random() < 0.5 or true(1, role)

    def steal():
        taken = min(2, coins[1])
        coins[0] += taken
        coins[1] -= taken

    def exchange():
        pool = hands[0] + [deck.pop(), deck.pop()]
        hands[0] = list(rng.choice(sorted({tuple(sorted(c)) for c in itertools.combinations(pool, len(hands[0]))})))

    try:
        if coins[0] >= 10:
            actions = ['coup']
        else:
            actions = ['income', 'foreign aid', 'tax', 'exchange'] + ['coup'] * (coins[0] >= 7) + ['assassinate'] * (coins[0] >= 3) + ['steal'] * (coins[1] >= 1)
        action = rng.choice(actions)
        if action == 'income':
            coins[0] += 1
        elif action == 'foreign aid':
            if rng.random() < 0.5 or not blocked(DUKE):
                coins[0] += 2
        elif action == 'coup':
            coins[0] -= 7
            lose(1)
        elif action == 'tax':
            if rng.random() < 0.5 or true(0, DUKE):
                coins[0] += 3
        elif action == 'exchange':
            if rng.random() < 0.5 or true(0, AMBASSADOR):
                exchange()
        elif action == 'steal':
            answers = ['let it pass', CAPTAIN, AMBASSADOR]
            answer = rng.choice(answers + ['challenge'])
            if answer == 'challenge':
                answer = rng.choice(answers) if true(0, CAPTAIN) else None
            if answer == 'let it pass' or answer in (CAPTAIN, AMBASSADOR) and not blocked(answer):
                steal()
        elif action == 'assassinate':
            answer = rng.choice(['lose a card'] * (cards[1] == 2) + ['block', 'challenge'])
            if answer == 'challenge':
                answer = 'block' if true(0, ASSASSIN) else None  # with one card left, it can only claim the Contessa
            if answer:
                coins[0] -= 3
            if answer == 'lose a card':
                lose(1)
            if answer == 'block' and not blocked(CONTESSA):
                raise Won(0)  # one card for the lie, one to the assassin
    except Won as w:
        return f'won by {w}'
    return f'{coins[0]}-{coins[1]} ' + ' '.join(''.join(map(str, sorted(h))) for h in hands)


def surprise(seen, chance, n):
    """Chi-squared test, as a number of standard deviations."""
    x = k = 0
    rest = [0, 0]
    for key in set(seen) | set(chance):
        expected = n * chance.get(key, 0)
        if expected < 10:
            rest[0] += seen.get(key, 0)
            rest[1] += expected
        else:
            x += (seen.get(key, 0) - expected) ** 2 / expected
            k += 1
    x += (rest[0] - rest[1]) ** 2 / max(rest[1], 1)
    return (x - k) / (2 * k) ** 0.5


ok = True
n = 200_000
for cards, coins in [((2, 2), (4, 3)), ((2, 2), (8, 1)), ((2, 1), (4, 3)), ((1, 2), (4, 3)), ((1, 1), (5, 2)), ((2, 2), (11, 5)), ((2, 2), (1, 0))]:
    out = subprocess.run([os.path.join(os.path.dirname(__file__), '..', 'build', 'test_rules'), *map(str, cards + coins), str(n)], capture_output=True, text=True).stdout
    rows = [line.split(',') for line in out.splitlines()]
    chance, games = {r[0]: float(r[1]) for r in rows}, {r[0]: int(r[2]) for r in rows}
    rng = random.Random(1)
    mine = collections.Counter(turn(rng, cards, coins) for _ in range(n))
    unknown = set(mine) - set(chance)
    a, b = surprise(mine, chance, n), surprise(games, chance, n)
    good = abs(sum(chance.values()) - 1) < 1e-6 and not unknown and a < 5 and b < 5
    ok &= good
    print(f'{cards[0]} cards against {cards[1]}, {coins[0]} coins against {coins[1]}: {len(chance)} ways to end; '
          f'simulation {a:+.1f} and games {b:+.1f} standard deviations from the tree: {"ok" if good else "WRONG " + str(sorted(unknown)[:5])}', flush=True)
sys.exit(not ok)
