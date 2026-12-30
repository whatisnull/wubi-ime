#pragma once
// macOS 输入法控制器：把 IMK 事件翻译成引擎的按键请求，并负责预编辑、上屏、
// 候选窗联动。行为对齐 Windows 侧的 WubiTextService（TSF）实现。
#import <Cocoa/Cocoa.h>
#import <InputMethodKit/InputMethodKit.h>

@class WubiCandidatePanel;

@interface WangWubiInputController : IMKInputController {
@private
    id _currentClient;          // 最近一次激活/收到按键的文本客户端
    WubiCandidatePanel *_panel;
    BOOL _hasMarked;            // 当前是否显示着内嵌预编辑（编码串）
    BOOL _clientSawMarked;      // 本次组合中客户端是否确实报告过 marked text
    NSUInteger _droppedStrikes; // 空闲时连续检测不到预编辑的次数（防抖，避免连打中误判）
    NSTimeInterval _lastKeyTime;// 最近一次按键时间戳
    NSTimer *_watchdog;         // 候选窗自愈校验（发现客户端已丢弃预编辑就收起）
    NSRect _lastCaretRect;      // 最近一次可信的输入光标矩形（屏幕坐标）
    __weak id _lastCaretClient; // 上述矩形所属的文本客户端
    BOOL _needAsyncAX;          // 本次客户端矩形不可用，需要异步查 AX 光标
    NSUInteger _asyncAXPref;    // 异步 AX 查询使用的预编辑起点
    NSUInteger _lastAsyncPref;  // 最近一次排队异步查询的预编辑起点
    NSString *_lastShownCode;   // 最近一次显示候选的编码（异步结果对齐用）
}
@end
