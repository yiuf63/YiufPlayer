// 单元测试：NFO 本地元数据解析
//
// 这是「本地优先」刮削的基础。重点测两类：
//   1. 正常 Kodi NFO 能解析出全部字段
//   2. 畸形输入不崩、且**不会误报成功**（误报会让调用方跳过在线兜底）

#include "model/nfo_parser.hpp"
#include "test_framework.hpp"

#include <filesystem>
#include <fstream>
#include <system_error>
#include <string>

using namespace muvik;
namespace fs = std::filesystem;

int main() {
    TEST_SUITE();

    // ── 正常解析 ──
    TEST_BEGIN("NFO / 完整 movie 解析全部字段");
    {
        const std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<movie>
  <title>星际穿越</title>
  <originaltitle>Interstellar</originaltitle>
  <plot>一支探险队穿越虫洞寻找人类新家园。</plot>
  <tagline>人类生于地球，注定不该在这里消亡</tagline>
  <year>2014</year>
  <premiered>2014-11-07</premiered>
  <rating>9.4</rating>
  <runtime>169</runtime>
  <genre>科幻</genre>
  <genre>冒险</genre>
  <genre>剧情</genre>
  <thumb aspect="poster">https://example.com/poster.jpg</thumb>
</movie>)";
        NfoMetadata m;
        std::string err;
        CHECK_TRUE(parseNfo(xml, m, &err), "解析成功");
        CHECK_EQ(m.title, std::string("星际穿越"), "标题");
        CHECK_EQ(m.original_title, std::string("Interstellar"), "原始标题");
        CHECK_EQ(m.year, 2014, "年份");
        CHECK_EQ(m.release_date, std::string("2014-11-07"), "上映日期");
        CHECK_TRUE(m.rating > 9.3 && m.rating < 9.5, "评分 9.4");
        CHECK_EQ(m.runtime_minutes, 169, "片长");
        CHECK_EQ(m.genres.size(), (size_t)3, "三个类型");
        CHECK_EQ(m.genreString(), std::string("科幻,冒险,剧情"), "类型逗号拼接");
        CHECK_EQ(m.poster, std::string("https://example.com/poster.jpg"), "海报");
        CHECK_TRUE(!m.plot.empty(), "简介非空");
    }

    TEST_BEGIN("NFO / 标签名不能被前缀误匹配");
    {
        // <title> 不能匹配到 <originaltitle>。
        // 手写解析最容易在这里出错：直接 find("<title") 会先命中
        // "<originaltitle>" 里的子串吗？—— 不会（那是 <originaltitle），
        // 但 find("<title") 会命中 "</title>" 之前的所有 <title 前缀，
        // 真正危险的是 xml.find("<title") 命中 "<titles>" 这类。
        const std::string xml = "<movie><originaltitle>Original</originaltitle>"
                                "<title>正式标题</title></movie>";
        NfoMetadata m;
        CHECK_TRUE(parseNfo(xml, m, nullptr), "解析成功");
        CHECK_EQ(m.title, std::string("正式标题"), "title 没被 originaltitle 干扰");
        CHECK_EQ(m.original_title, std::string("Original"), "originaltitle 正确");
    }

    TEST_BEGIN("NFO / 长标签名不吞掉短标签");
    {
        // 手写解析最容易踩的坑：find("<title") 会先命中 "<titles" 的开头。
        // 不做「标签名后必须是 > 或空白」的检查，就会取到错误的值。
        const std::string xml = "<movie><titles>错误</titles>"
                                "<title>正确</title></movie>";
        NfoMetadata m;
        parseNfo(xml, m, nullptr);
        CHECK_EQ(m.title, std::string("正确"), "<titles> 不干扰 <title>");
    }

    TEST_BEGIN("NFO / XML 实体解码");
    {
        // "Fast & Furious" 在 XML 里写作 "Fast &amp; Furious"，
        // 不解码会把 &amp; 原样显示给用户。
        const std::string xml = "<movie><title>Fast &amp; Furious</title>"
                                "<plot>a &lt; b &amp;&amp; c &gt; d</plot></movie>";
        NfoMetadata m;
        CHECK_TRUE(parseNfo(xml, m, nullptr), "解析成功");
        CHECK_EQ(m.title, std::string("Fast & Furious"), "&amp; 解码为 &");
        CHECK_EQ(m.plot, std::string("a < b && c > d"), "多个实体都解码");
    }

    TEST_BEGIN("NFO / 剧集 episode 也能读 title");
    {
        const std::string xml = "<episodedetails><title>第 8 集</title>"
                                "<season>1</season><episode>8</episode></episodedetails>";
        NfoMetadata m;
        CHECK_TRUE(parseNfo(xml, m, nullptr), "剧集 NFO 可解析");
        CHECK_EQ(m.title, std::string("第 8 集"), "剧集标题");
    }

    // ── 容错 ──
    TEST_BEGIN("NFO / 畸形输入不崩且不误报成功");
    {
        NfoMetadata m;
        std::string err;

        CHECK_TRUE(!parseNfo("", m, &err), "空串返回失败");
        CHECK_TRUE(!parseNfo("not xml at all", m, &err), "纯文本返回失败");
        CHECK_TRUE(!parseNfo("<movie>", m, &err), "只有开标签返回失败");
        // 空壳：没有任何可用字段。必须返回失败 —— 否则调用方会以为
        // 已经拿到元数据，从而不再回退到在线刮削。
        CHECK_TRUE(!parseNfo("<movie></movie>", m, &err), "空 movie 返回失败");
    }

    TEST_BEGIN("NFO / 非法数值退化为未知而不是 0 分");
    {
        const std::string xml = "<movie><title>X</title>"
                                "<year>null</year><rating>0</rating>"
                                "<runtime>-5</runtime></movie>";
        NfoMetadata m;
        CHECK_TRUE(parseNfo(xml, m, nullptr), "仍能解析出 title");
        CHECK_EQ(m.year, 0, "year=null 退化为 0");
        CHECK_TRUE(m.rating < 0, "rating=0 视为无评分（0 分不是有效评分）");
        CHECK_EQ(m.runtime_minutes, -1, "负片长视为未知");
    }

    TEST_BEGIN("NFO / 缺 title 仍算成功（片名可从文件名兜底）");
    {
        const std::string xml = "<movie><plot>有简介没标题</plot></movie>";
        NfoMetadata m;
        CHECK_TRUE(parseNfo(xml, m, nullptr), "有 plot 就算成功");
        CHECK_TRUE(m.title.empty(), "title 为空");
        CHECK_TRUE(!m.plot.empty(), "plot 有值");
    }

    TEST_BEGIN("NFO / year 越界视为未知");
    {
        NfoMetadata m;
        CHECK_TRUE(parseNfo("<movie><title>X</title><year>0</year></movie>", m, nullptr),
                   "解析成功");
        CHECK_EQ(m.year, 0, "year=0 视为未知");
        NfoMetadata m2;
        parseNfo("<movie><title>X</title><year>99999</year></movie>", m2, nullptr);
        CHECK_EQ(m2.year, 0, "超大年份视为未知");
    }

    // ── 文件查找 ──
    TEST_BEGIN("NFO / 查找同名 .nfo");
    {
        const fs::path dir = "/tmp/muvik_nfo_test";
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "movie.nfo") << "<movie><title>A</title></movie>";
        std::ofstream(dir / "The.Matrix.1999.nfo") << "<movie><title>B</title></movie>";

        const std::string media = (dir / "The.Matrix.1999.mkv").string();
        const std::string found = findNfoFor(media);
        CHECK_EQ(found, (dir / "The.Matrix.1999.nfo").string(), "优先同名 nfo");
    }

    TEST_BEGIN("NFO / 没有同名时回退到 movie.nfo");
    {
        const fs::path dir = "/tmp/muvik_nfo_test2";
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "movie.nfo") << "<movie><title>A</title></movie>";
        const std::string found = findNfoFor((dir / "随便什么.mkv").string());
        CHECK_EQ(found, (dir / "movie.nfo").string(), "回退到 movie.nfo");
    }

    TEST_BEGIN("NFO / 都没有时返回空");
    {
        CHECK_EQ(findNfoFor("/nonexistent/dir/x.mkv"), std::string(""), "不存在返回空");
        CHECK_EQ(findNfoFor(""), std::string(""), "空路径返回空");
    }

    // ── 本地海报 ──
    TEST_BEGIN("海报 / 优先级与大小写不敏感");
    {
        const fs::path dir = "/tmp/muvik_poster_test";
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "The.Matrix.1999-poster.jpg") << "x";

        const std::string media = (dir / "The.Matrix.1999.mkv").string();
        CHECK_EQ(findLocalPoster(media), (dir / "The.Matrix.1999-poster.jpg").string(),
                 "优先 <base>-poster.jpg");
    }

    TEST_BEGIN("海报 / 回退到 poster.jpg");
    {
        const fs::path dir = "/tmp/muvik_poster_test2";
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "poster.jpg") << "x";
        CHECK_EQ(findLocalPoster((dir / "x.mkv").string()),
                 (dir / "poster.jpg").string(), "回退 poster.jpg");
    }

    TEST_BEGIN("海报 / 大写扩展名也能找到");
    {
        const fs::path dir = "/tmp/muvik_poster_test3";
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "poster.JPG") << "x";
        // 从 Windows 拷过来的片源常见 .JPG。
        //
        // 注意：macOS 默认文件系统大小写不敏感，所以这里 findLocalPoster
        // 走的是「直接拼 .jpg」那条快路径，返回的路径大小写与原文件不同
        // 但指向同一个文件。断言不能写死期望的大小写，要用等价判断。
        const std::string got = findLocalPoster((dir / "x.mkv").string());
        std::error_code ec;
        const bool same = !got.empty() &&
            fs::equivalent(got, dir / "poster.JPG", ec);
        CHECK_TRUE(same, "大写 .JPG 也能定位到（路径等价）");
    }

    TEST_BEGIN("海报 / 没有时返回空");
    {
        CHECK_EQ(findLocalPoster("/nonexistent/x.mkv"), std::string(""), "不存在返回空");
        CHECK_EQ(findLocalFanart("/nonexistent/x.mkv"), std::string(""), "背景图同");
    }

    TEST_BEGIN("背景图 / fanart 查找");
    {
        const fs::path dir = "/tmp/muvik_fanart_test";
        fs::remove_all(dir);
        fs::create_directories(dir);
        std::ofstream(dir / "fanart.jpg") << "x";
        CHECK_EQ(findLocalFanart((dir / "x.mkv").string()),
                 (dir / "fanart.jpg").string(), "找到 fanart.jpg");
    }

    fs::remove_all("/tmp/muvik_nfo_test");
    fs::remove_all("/tmp/muvik_nfo_test2");
    fs::remove_all("/tmp/muvik_poster_test");
    fs::remove_all("/tmp/muvik_poster_test2");
    fs::remove_all("/tmp/muvik_poster_test3");
    fs::remove_all("/tmp/muvik_fanart_test");

    TEST_SUMMARY();
}
