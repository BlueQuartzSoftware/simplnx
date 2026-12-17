#pragma once

#include <vector>

namespace fonts
{

// Simple Base64 decoder.  This is used at startup to decode the string
// literals containing embedded resource data, namely font files in TTF form.
//
inline void Base64Decode(char const* input, std::vector<unsigned char>& output)
{
  int index = 0;
  int data = 0;
  int held = 0;
  while(int symbol = static_cast<unsigned char>(input[index++]))
  {
    if(symbol == '=')
    {
      break;
    }
    int value = 0;
    if('A' <= symbol && symbol <= 'Z')
    {
      value = symbol - 'A';
    }
    else if('a' <= symbol && symbol <= 'z')
    {
      value = symbol - 'a' + 26;
    }
    else if('0' <= symbol && symbol <= '9')
    {
      value = symbol - '0' + 52;
    }
    else if(symbol == '+')
    {
      value = 62;
    }
    else if(symbol == '/')
    {
      value = 63;
    }
    data = data << 6 | value;
    held += 6;
    if(held >= 8)
    {
      held -= 8;
      output.push_back(static_cast<unsigned char>((data >> held) & 0xff));
      data &= (1 << held) - 1;
    }
  }
}
} // namespace fonts
