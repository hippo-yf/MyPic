#pragma once
#include <iterator>
#include <random>

inline constexpr const wchar_t *welcomeVerses[] = {
    L"快门轻响，海浪停在半空",       L"相纸微黄，那天的雪还白着",     L"风吹过合影，谁也没有眨眼",
    L"那年夏天，藏在你卷起的裤脚里", L"照片背面，母亲的字还年轻",     L"一张旧照，推开了故乡的门",
    L"多年以后，才看见窗边的父亲",   L"你一回头，满街的灯都亮了",     L"山路转了个弯，忽然有了海",
    L"沿着溪声走，走到云深处",       L"小船划开了两岸的青山",         L"雨停了，屋檐还在数着雨滴",
    L"夕阳在每扇窗里住了一会儿",     L"雪落满山，村庄只露出炊烟",     L"月亮落进碗里，晚饭也香了",
    L"一只白鹭，把水田分成两半",     L"去看海吧，趁暮色还浅",         L"车窗一格一格，放映着春天",
    L"地图折痕里，有座去过的小城",   L"走错的那条路，开满了野花",     L"我们追着风筝，跑出了画面",
    L"赤脚走过夏天，鞋里装满了沙",   L"在陌生的小镇，听见熟悉的乡音", L"借一夜星光，睡在山河之间",
    L"日子慢下来，听得见花开",       L"赶了半生的路，坐看一朵云",     L"人间值得留步的，还有一盏灯",
    L"年岁长了，故乡的巷子短了",     L"一生有几回，能把落日看完",     L"童年的秋千，还在树影里摇晃",
    L"老友相逢，笑声还是少年",       L"等我们老了，再来这里拍一张",
};

inline const wchar_t *welcomeVerse() {
    static_assert(std::size(welcomeVerses) >= 20 && std::size(welcomeVerses) <= 50);
    static const auto line = welcomeVerses[std::random_device{}() % std::size(welcomeVerses)];
    return line;
}
