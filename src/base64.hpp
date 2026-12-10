#pragma once
#include <string>
namespace util {
inline int b64_value(char c) {
    if(c>='A'&&c<='Z') return c-'A';
    if(c>='a'&&c<='z') return c-'a'+26;
    if(c>='0'&&c<='9') return c-'0'+52;
    if(c=='+') return 62;
    if(c=='/') return 63;
    return -1;
}
inline bool base64_decode(const std::string& in,std::string& out) {
    out.clear();
    out.reserve(in.size()/4*3);
    int buffer=0,bits=0;
    for(char c:in) {
        if(c=='='||c=='\n'||c=='\r') {
            continue;
        }
        int v=b64_value(c);
        if(v<0) {
            return false;
        }
        buffer=(buffer<<6)|v;
        bits+=6;
        if(bits>=8) {
            bits-=8;
            out.push_back(static_cast<char>((buffer>>bits)&0xFF));
        }
    }
    return true;
}
inline void base64_encode(const std::string& in,std::string& out) {
    static const char* table="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    out.clear();
    int buffer=0,bits=0;
    for(unsigned char c:in) {
        buffer=(buffer<<8)|c;
        bits+=8;
        while(bits>=6) {
            bits-=6;
            out.push_back(table[(buffer>>bits)&0x3F]);
        }
    }
    if(bits>0) {
        out.push_back(table[(buffer<<(6-bits))&0x3F]);
    }
    while(out.size()%4) {
        out.push_back('=');
    }
}
}
