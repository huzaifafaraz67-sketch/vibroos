#include <stdint.h>
#include <stddef.h>

/* Recursive-descent arithmetic service, isolated from DOM and filesystem.
 * Grammar: sum -> product -> unary -> number | '(' sum ')'.
 * No eval, no JS Function constructor, and no host imports.
 */
#define LIMIT 1024
static char input[LIMIT];
static uint32_t position;
static uint32_t error;
static uint32_t depth;
static double answer;

uintptr_t calc_input_ptr(void) { return (uintptr_t)input; }
uint32_t calc_input_limit(void) { return LIMIT; }
static char peek(void) {
    return position < LIMIT ? input[position] : 0;
}
static void whitespace(void) {
    while (peek() == ' ' || peek() == '\t' || peek() == '\n') position++;
}
static int digit(char c) { return c >= '0' && c <= '9'; }
static double sum(void);
static double number(void) {
    whitespace();
    uint32_t digits = 0;
    double value = 0;
    while (digit(peek())) {
        digits++;
        value = value * 10 + (peek() - '0');
        position++;
    }
    if (peek() == '.') {
        position++;
        double place = 0.1;
        while (digit(peek())) {
            digits++;
            value += (peek() - '0') * place;
            place *= 0.1;
            position++;
        }
    }
    if (!digits) {
        error = 1;
        return 0;
    }
    if (peek() == 'e' || peek() == 'E') {
        position++;
        int sign = 1;
        if (peek() == '+' || peek() == '-') {
            if (peek() == '-') sign = -1;
            position++;
        }
        uint32_t exponent = 0;
        uint32_t count = 0;
        while (digit(peek())) {
            exponent = exponent * 10 + (peek() - '0');
            position++;
            count++;
            if (exponent > 308) {
                error = 4;
                return 0;
            }
        }
        if (!count) error = 1;
        for (uint32_t i = 0; i < exponent; i++) value = sign > 0 ? value * 10 : value / 10;
    }
    return value;
}
static double unary(void) {
    whitespace();
    if (++depth > 64) {
        error = 3;
        depth--;
        return 0;
    }
    double value;
    if (peek() == '+' || peek() == '-') {
        char sign = peek();
        position++;
        value = unary();
        if (sign == '-') value = -value;
    } else if (peek() == '(') {
        position++;
        value = sum();
        whitespace();
        if (peek() != ')') { if (!error) error = 1; }
        else position++;
    } else value = number();
    depth--;
    return value;
}
static double product(void) {
    double value = unary();
    while (!error) {
        whitespace();
        char op = peek();
        if (op != '*' && op != '/') break;
        position++;
        double right = unary();
        if (op == '*') value *= right;
        else if (right == 0) error = 2;
        else value /= right;
    }
    return value;
}
static double sum(void) {
    double value = product();
    while (!error) {
        whitespace();
        char op = peek();
        if (op != '+' && op != '-') break;
        position++;
        double right = product();
        value = op == '+' ? value + right : value - right;
    }
    return value;
}
uint32_t calc_evaluate(void) {
    position = error = depth = 0;
    answer = sum();
    whitespace();
    if (peek() && !error) error = 1;
    if (answer != answer || answer > 1.7976931348623157e308 || answer < -1.7976931348623157e308) error = 4;
    return error;
}
double calc_result(void) { return answer; }
uint32_t calc_error_position(void) { return position; }
