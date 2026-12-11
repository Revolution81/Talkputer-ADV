// Talkputer shared types.
// They live in a header so the Arduino build's auto-generated function
// prototypes (placed near the top of the .ino) can see them.
#pragma once
#include <stdint.h>

// A custom effect made in the Effect Maker
struct CustomFx {
  char  name[12];
  float rate;     // pitch + speed, 0.40 .. 2.00
  float echo;     // 0..1
  float robot;    // 0..1
  float wobble;   // 0..1
  float radio;    // 0..1
  float grit;     // 0..1
  bool  reverse;
};

// Which tape animations an effect gets
struct FxLook { bool gear, rings, wobble, fizz, shake, zip, stutter; };

// Edge-triggered key presses for one loop pass
struct Keys { char ch[8]; int n; bool enter, del, space, esc; };
