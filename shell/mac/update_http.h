#pragma once

#import <Foundation/Foundation.h>

#include <string>

constexpr NSTimeInterval kXiaotuUpdateRequestTimeout = 10;

NSDictionary* XiaotuFetchJSON(NSURL* url, NSString** errorOut);
bool XiaotuFetchRawBody(NSURL* url, std::string& body, std::string& err);
