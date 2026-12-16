#include "greet.h"

#include <string>

extern "C" const char* greet_text(void) {
    static const std::string text = "graph libstdc++";
    return text.c_str();
}

extern "C" int greet_answer(void) {
    const std::string answer = "42";
    return answer.size() == 2 ? 42 : 0;
}
