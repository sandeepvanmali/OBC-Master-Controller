#ifndef PC_ARDUINO_H
#define PC_ARDUINO_H

#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <iostream>
#include <string>

constexpr int HEX = 16;
constexpr int BIN = 2;
constexpr int DEC = 10;

class SerialClass
{
public:
    void begin(unsigned long baud) {}

    void print(const char *value)
    {
        std::cout << value;
    }

    template<typename T>
    void print(T value)
    {
        std::cout << +value;
    }

    template<typename T>
    void print(T value, int base)
    {
        if (base == HEX)
        {
            std::cout << std::uppercase
                      << std::hex << +value
                      << std::dec;
        }
        else if (base == BIN)
        {
            uint64_t n = static_cast<uint64_t>(value);
            std::string bits;

            do
            {
                bits = char('0' + (n & 1)) + bits;
                n >>= 1;
            }
            while (n);

            std::cout << bits;
        }
        else
        {
            std::cout << +value;
        }
    }

    void println()
    {
        std::cout << '\n';
    }

    template<typename T>
    void println(T value)
    {
        print(value);
        println();
    }

    template<typename T>
    void println(T value, int base)
    {
        print(value, base);
        println();
    }
};

inline SerialClass Serial;

inline void delay(unsigned long ms) {}
inline void delayMicroseconds(unsigned int us) {}

#endif
