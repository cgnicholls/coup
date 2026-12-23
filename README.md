# Two-player Coup, nearly solved

A program that plays the bluffing card game [Coup](https://en.wikipedia.org/wiki/Coup_(game)) with two
players, close to perfectly. It learned from nothing but the rules, by playing against itself. An
opponent who knew its strategy exactly, down to how often it bluffs with every hand, would win only
about two more games in a hundred than against perfect play.

- **[How it works](https://cgnicholls.github.io/posts/solving-coup/)**: the full story, with diagrams and an example game
- **[Play against it](https://cgnicholls.github.io/coup/)** in your browser

This repository has the code that trains it, measures it and plays with it, and the strategy that
came out (`strategy.bin`). There is also the one that the story describes (`post.bin`), from a day of
experiments before the code was cleaned up. The two learned separately, and open the game almost alike.

## Try it

You need a C++ compiler (GCC or Clang) on Linux or a Mac.

```sh
git clone https://github.com/cgnicholls/coup && cd coup
make
build/play strategy.bin hints     # play against it; hints show your chance of winning with every choice
build/openings strategy.bin       # what it does on the first turn, hand by hand
build/exploit strategy.bin        # how much it loses to an opponent who knows its strategy exactly
build/tournament strategy.bin     # how it does against simple strategies
make test
make web                          # the browser game, in build/web
```

## Train it yourself

This needs Python with PyTorch. No GPU is necessary.

```sh
python3 train.py runs/a           # or, without installing anything first: uv run train.py runs/a
build/exploit runs/a/strategy.bin
```

`strategy.bin` is the result of this. It took just under three hours on two cores of an Intel server.
After 11 minutes the network knew endings with one card each, and after half an hour those with two
cards against one. After 80 minutes it could play whole games, and lost 2.8 points to an opponent who
knew its strategy (following positions down to 1.5 in 10,000, see [Results](#results)). From then on an
exploiter pointed out its mistakes, which brought that down to 1.8. The processor had matrix
instructions (AMX) that compute the network about five times faster, so on others a run takes longer,
or more cores.

A run that was stopped goes on where it left off. Networks from separate runs make different mistakes,
so averaging them can help: `post.bin` is an average of three, which lose 2.0 to 2.4 points alone and
1.8 together.

```sh
python3 train.py --join joined.bin runs/a runs/b runs/c
```

## How it works, in short

1. **One turn is solved exactly.** Everything that can happen in a turn is a tree of a few hundred
   public situations (`src/turn.hpp`). For all hands that either player could hold there, the program finds
   how to play by counterfactual regret minimisation (`src/search.hpp`): both sides start out
   playing at random, and shift towards what they regret not having done. Their average play approaches
   an equilibrium.
2. **A network says what comes after.** The search stops at the end of the turn. There, a small neural
   network (`src/network.hpp`) says what every hand is worth, given the coins, the face-up cards and
   how likely every hand is. As the plan changes, so do those chances, and the network is asked again.
3. **The network learns from the searches.** Self-play (`src/selfplay.cpp`) searches millions of
   positions, and `train.py` teaches the network to predict what each hand turned out to be worth.
   Better networks make better searches, which make better lessons. Training starts with the end of
   the game and works backwards.
4. **Plans keep their promises.** Every turn is planned afresh, and nothing would stop a new plan from
   undoing what the last one relied on. So each plan has to leave the opponent's hands no better off
   than the last plan had allowed.
5. **An exploiter checks it.** `src/exploit.cpp` works out the best way to play against the
   strategy, to the end of the game. What it wins is the measure of how far the strategy is from
   perfect, and the positions it finds are what the next round of training concentrates on.

This is the recipe of [DeepStack](https://arxiv.org/abs/1701.01724) and
[ReBeL](https://arxiv.org/abs/2007.13544), which were made for poker.

## Results

How much an opponent who knows the strategy exactly wins above the value of the game, in points
(games in a hundred). It follows its best line of play until positions become rarer than the limit,
so these are lower bounds.

| Positions followed down to | `strategy.bin` | `post.bin` |
|---|---|---|
| 1 in 1,000 (`build/exploit strategy.bin 1e-3`) | 1.5 | 1.8 |
| 3 in 10,000 (`3e-4`) | 1.7 | 2.1 |
| 1 in 10,000 (`1e-4`) | 1.8 | 2.4 |

These are averages over five slightly different lengths of search. A single one can differ by 0.2.

`strategy.bin` against simple strategies (`src/game.hpp`), over 2,000 games each, give or take two points:

| Opponent | Games won |
|---|---|
| Always steals | 84% |
| Assassin rush | 81% |
| Compulsive liar | 81% |
| Random | 80% |
| Always claims the Duke | 69% |
| Card counter | 66% |
| Honest | 64% |
| Honest, challenges everything | 59% |

It does not do better against honest players because it does not try to. It plays so that nobody can
beat it, not so as to punish particular mistakes.

## Rules

Fifteen cards, two each; the player who moves first starts with one coin and the other with two; with ten
coins you have to launch a Coup. All actions, blocks and challenges are there, including losing two
cards in one turn. Three details are fixed:

- A player who can prove a claim that is challenged always does.
- After an Exchange, the players forget which cards went back into the deck.
- The tournament calls a game a draw after 200 turns. That has not happened yet.

## Files

| | |
|---|---|
| `src/turn.hpp` | The rules: everything that can happen in a turn, with exact chances |
| `src/position.hpp` | What is known at the start of a turn |
| `src/search.hpp` | Solving a turn, keeping promises, and moving on to the next turn |
| `src/network.hpp`, `src/amx.hpp` | The value network, and a faster way to compute it on Intel servers |
| `src/game.hpp`, `src/words.hpp` | Games with real cards, the agent, and simple strategies; names for cards and moves |
| `src/exploiter.hpp`, `src/exploit.cpp` | The best reply to a plan, and to the whole strategy |
| `src/selfplay.cpp`, `train.py` | Training |
| `src/play.cpp`, `src/openings.cpp`, `src/tournament.cpp` | The other programs |
| `src/parallel.hpp`, `src/random.hpp` | Many searches at once; random numbers |
| `web/` | The browser game: the same agent, compiled to WebAssembly |
| `tests/` | The rules against an independent simulation, and checks of the search and the network |

Chris Nicholls and [Claude](https://claude.ai), December 2026.
