#pragma once
// 设置页、串口、网页和签名工具共用此版本号，升级时只修改这一处。
#define DIAL_VERSION 85
// 内层宏把已经展开的数字转换成字符串。
#define DIAL_STR_INNER(n) #n
// 外层先展开版本宏，否则会得到宏名本身。
#define DIAL_STR(n) DIAL_STR_INNER(n)
// 在数字前加上小写版本前缀，供设置页和串口共用。
#define DIAL_TAG "v" DIAL_STR(DIAL_VERSION)
