// Names for cards and moves.
#pragma once
#include "game.hpp"

namespace coup {

inline const char* roleName(int r) {
  static const char* names[] = {"Duke", "Assassin", "Captain", "Ambassador", "Contessa"};
  return names[r];
}
inline std::string inWords(const Cards& c) {
  std::string s;
  for (int r = 0; r < ROLES; r++)
    for (int k = 0; k < c[r]; k++) s += (s.empty() ? "" : " + ") + std::string(roleName(r));
  return s;
}
inline const char* actionName(int a) {
  static const char* names[] = {"Income", "Foreign Aid", "Coup", "Tax", "Assassinate", "Steal", "Exchange"};
  return names[a];
}
// The role that an option claims to have, or -1.
inline int claimedBy(int question, int a) {
  static constexpr int BY_ACTION[] = {-1, -1, -1, DUKE, ASSASSIN, CAPTAIN, AMBASSADOR};
  if (question == CHOOSE_ACTION) return BY_ACTION[a];
  if (question == ON_FOREIGN_AID && a == 1) return DUKE;
  if (question == ON_ASSASSINATE && a == 1) return CONTESSA;
  if (question == ON_STEAL || question == ON_STEAL_PROVEN) return a == 1 ? CAPTAIN : a == 2 ? AMBASSADOR : -1;
  return -1;
}
// What it means to choose option `a` here.
inline std::string inWords(const Node& at, int a) {
  const int role = claimedBy(at.question, a);
  const std::string claim = role < 0 ? "" : std::string(", claiming the ") + roleName(role);
  switch (at.question) {
    case CHOOSE_ACTION: return actionName(a) + claim;
    case LOSE_CARD: return std::string("turn up the ") + roleName(a);
    case KEEP_CARDS: return "keep " + inWords(cardSets(at.cards[0])[a]);
    case ON_BLOCK: return a ? "challenge the block" : "accept the block";
    default: break;
  }
  if (role >= 0) return "block it" + claim;
  if (a > 0) return "challenge";
  return at.question == ON_ASSASSINATE ? "lose a card" : "let it pass";
}

}  // namespace coup
