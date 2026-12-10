#pragma once
#include <string>
// Feishu webhook helpers; implementations are platform-specific (WinHTTP on
// Windows, libcurl on Linux) and live in the notifier translation units.
namespace feishu {
// base64(HMAC-SHA256(key = timestamp + "\n" + secret, message = ""))
std::string sign(const std::string& timestamp,const std::string& secret);
// POST {"msg_type":"text","content":{"text":text}} (adds timestamp/sign when
// secret is non-empty); returns true when Feishu replies code==0.
bool post(const std::string& url,const std::string& secret,const std::string& text);
}
