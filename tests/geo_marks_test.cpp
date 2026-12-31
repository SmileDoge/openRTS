// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Marks and lines out of .gpx and .kml files (formats/geo_marks.hpp): both
// formats' marks, lines and their breaks, the folders, the colours by the
// styles, CDATA, entities and prefixes; the latitude and the longitude each
// in its place; other encodings; what is not loaded counted; bad
// coordinates left out and counted; broken files refused with their line;
// the depth, the points and the size limited; a document type's entities
// never expanded; a .kmz. The files are made up.

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>

#include <openrts/core/zip_archive.hpp>
#include <openrts/formats/geo_marks.hpp>

using namespace openrts::formats;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(const bool condition, const std::string& message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
}

[[nodiscard]] bool at(const GeoPoint& p, const double latitude, const double longitude) {
    return std::abs(p.latitude - latitude) < 1e-9 && std::abs(p.longitude - longitude) < 1e-9;
}

[[nodiscard]] std::string where(const GeoPoint& p) {
    return std::to_string(p.latitude) + ", " + std::to_string(p.longitude);
}

constexpr std::string_view gpx = R"(<?xml version="1.0" encoding="UTF-8" standalone="no"?>
<!-- made up -->
<g:gpx xmlns:g="http://www.topografix.com/GPX/1/1" version="1.1" creator="test">
  <g:metadata><g:name>Перегон</g:name><g:time>2026-12-27T00:00:00Z</g:time></g:metadata>
  <g:wpt lat="51.25" lon="33.5"><g:ele>120</g:ele><g:name>  км
     12 </g:name><g:desc>Столб &amp; &lt;знак&gt;</g:desc></g:wpt>
  <g:wpt lat='51.26' lon='33.51'><g:cmt>Без имени &#1052;&#x31;</g:cmt><g:extensions><osmand:color xmlns:osmand="x">#aa10FF20</osmand:color></g:extensions></g:wpt>
  <g:wpt lat="51.27" lon="233.51"><g:name>off the globe</g:name></g:wpt>
  <g:wpt lat="51,27" lon="33.51"><g:name>a comma</g:name></g:wpt>
  <g:wpt lon="33.51"><g:name>no latitude</g:name></g:wpt>
  <g:rte><g:name>Подход</g:name>
    <g:rtept lat="51.1" lon="33.1"/><g:rtept lat="51.2" lon="33.2"><g:name>x</g:name></g:rtept>
  </g:rte>
  <g:trk><g:name>I главный</g:name><g:extensions><gpxx:TrackExtension xmlns:gpxx="y"><gpxx:DisplayColor>DarkBlue</gpxx:DisplayColor></gpxx:TrackExtension></g:extensions>
    <g:trkseg><g:trkpt lat="51.0" lon="33.0"><g:ele>1</g:ele></g:trkpt><g:trkpt lat="NaN" lon="33.0"/><g:trkpt lat="51.001" lon="33.001"/><g:trkpt lat="51.002" lon="33.002"/></g:trkseg>
    <g:trkseg><g:trkpt lat="51.01" lon="33.01"/><g:trkpt lat="51.011" lon="33.011"/></g:trkseg>
    <g:trkseg><g:trkpt lat="51.02" lon="33.02"/></g:trkseg>
  </g:trk>
</g:gpx>)";

void a_gpx() {
    const auto read = read_geo_marks(gpx);
    check(read.ok(), "a GPX: " + read.error());
    if (!read.ok()) return;
    const auto& m = *read.marks;
    check(m.title == "Перегон", "its title: " + m.title);
    check(m.marks.size() == 2 && m.lines.size() == 2, "2 marks and 2 lines: " + std::to_string(m.marks.size()) + ", " + std::to_string(m.lines.size()));
    if (m.marks.size() != 2 || m.lines.size() != 2) return;
    check(at(m.marks[0].at, 51.25, 33.5), "the latitude is the latitude: " + where(m.marks[0].at));
    check(m.marks[0].name == "км 12", "the name in one line: '" + m.marks[0].name + "'");
    check(m.marks[0].description == "Столб & <знак>", "entities: " + m.marks[0].description);
    check(!m.marks[0].colour, "no colour of its own");
    check(m.marks[1].name == "Без имени М1", "the comment for a name, numbers as characters: " + m.marks[1].name);
    check(m.marks[1].colour == 0x10FF20u, "a colour in the extensions");
    check(m.bad_points == 4, "bad places counted: " + std::to_string(m.bad_points));
    check(m.lines[0].name == "Подход" && m.lines[0].parts.size() == 1 && m.lines[0].parts[0].size() == 2 && at(m.lines[0].parts[0][1], 51.2, 33.2), "a route");
    const auto& track = m.lines[1];
    check(track.name == "I главный" && track.colour == 0x00008Bu, "a track, Garmin's colour");
    check(track.parts.size() == 2 && track.parts[0].size() == 3 && track.parts[1].size() == 2, "its break kept, a run of one point dropped: "
                                                                                                    + std::to_string(track.parts.size()));
    check(at(track.parts[1][0], 51.01, 33.01), "after the break: " + where(track.parts[1][0]));
    check(m.line_points == 7, "the lines' points: " + std::to_string(m.line_points));
    const auto old = read_geo_marks("<gpx version=\"1.0\"><name>Old</name><wpt lat=\"-10\" lon=\"-20\"/></gpx>");
    check(old.ok() && old.marks->title == "Old" && old.marks->marks.size() == 1 && at(old.marks->marks[0].at, -10, -20) && old.marks->marks[0].name.empty(),
          "GPX 1.0, a mark without a name");
}

constexpr std::string_view kml = R"(<?xml version="1.0" encoding="UTF-8"?>
<kml xmlns="http://www.opengis.net/kml/2.2" xmlns:gx="http://www.google.com/kml/ext/2.2">
<Document>
  <name>Станция</name>
  <Folder>
    <name>Знаки</name>
    <Placemark><name>Н</name><description><![CDATA[<b>Входной</b> & прочее]]></description><styleUrl>#post</styleUrl>
      <Point><coordinates>33.5,51.25,0</coordinates></Point></Placemark>
    <Folder><name>Столбы</name>
      <Placemark><name>12</name><Style><IconStyle><color>ff00ff80</color><Icon><href>http://example.org/a.png</href></Icon></IconStyle></Style>
        <Point><coordinates> 33.6, 51.35 </coordinates></Point></Placemark>
    </Folder>
  </Folder>
  <Folder><Placemark><name>Пути</name><styleUrl>line</styleUrl>
    <MultiGeometry>
      <LineString><tessellate>1</tessellate><coordinates>
        33.10,51.10,0 33.11,51.11
        33.12,51.12,5</coordinates></LineString>
      <LineString><coordinates>33.20,51.20 33.21,51.21 200,51.21 x,y</coordinates></LineString>
      <Point><coordinates>33.3,51.3</coordinates></Point>
    </MultiGeometry></Placemark></Folder>
  <Placemark><name>Парк</name><Polygon>
    <outerBoundaryIs><LinearRing><coordinates>33,51 34,51 34,52</coordinates></LinearRing></outerBoundaryIs>
    <innerBoundaryIs><LinearRing><coordinates>33.4,51.4 33.5,51.4 33.5,51.5 33.4,51.4</coordinates></LinearRing></innerBoundaryIs>
  </Polygon></Placemark>
  <Placemark><name>Проезд</name><Style><LineStyle><color>7f0000ff</color><width>4</width></LineStyle></Style>
    <gx:MultiTrack><gx:Track><when>2026-12-27T00:00:00Z</when><gx:coord>33.0 51.0 100</gx:coord><gx:coord>33.01 51.01 100</gx:coord></gx:Track>
    <gx:Track><gx:coord>33.02 51.02 1</gx:coord><gx:coord>33.03 51.03 1</gx:coord></gx:Track></gx:MultiTrack></Placemark>
  <NetworkLink><name>there</name><Link><href>http://example.org/more.kml</href></Link></NetworkLink>
  <GroundOverlay><Icon><href>http://example.org/a.jpg</href></Icon></GroundOverlay>
  <Style id="n"><IconStyle><color>ffd18802</color><Icon><href>http://example.org/pin.png</href></Icon></IconStyle></Style>
  <Style id="h"><IconStyle><color>ff0000ff</color></IconStyle></Style>
  <StyleMap id="post"><Pair><key>normal</key><styleUrl>#n</styleUrl></Pair><Pair><key>highlight</key><styleUrl>#h</styleUrl></Pair></StyleMap>
  <Style id="line"><LineStyle><color>ff3c14dc</color></LineStyle></Style>
</Document></kml>)";

void a_kml() {
    const auto read = read_geo_marks(kml);
    check(read.ok(), "a KML: " + read.error());
    if (!read.ok()) return;
    const auto& m = *read.marks;
    check(m.title == "Станция", "its title: " + m.title);
    check(m.marks.size() == 3 && m.lines.size() == 3, "3 marks and 3 lines: " + std::to_string(m.marks.size()) + ", " + std::to_string(m.lines.size()));
    if (m.marks.size() != 3 || m.lines.size() != 3) return;
    check(at(m.marks[0].at, 51.25, 33.5), "KML has the longitude first: " + where(m.marks[0].at));
    check(at(m.marks[1].at, 51.35, 33.6), "a blank after the comma: " + where(m.marks[1].at));
    check(m.marks[0].description == "<b>Входной</b> & прочее", "CDATA as it is: " + m.marks[0].description);
    check(m.folders[m.marks[0].folder] == "Знаки" && m.folders[m.marks[1].folder] == "Знаки / Столбы" && m.folders[m.lines[0].folder].empty(),
          "the folders: " + m.folders[m.marks[1].folder]);
    check(m.marks[0].colour == 0x0288D1u, "the colour by the style map's normal style, aabbggrr");
    check(m.marks[1].colour == 0x80FF00u, "its own style's");
    check(m.lines[0].colour == 0xDC143Cu, "a line's style by an address without '#'");
    check(m.lines[0].parts.size() == 2 && m.lines[0].parts[0].size() == 3 && m.lines[0].parts[1].size() == 2, "a geometry of two lines: one line, a break in it");
    check(m.bad_points == 2, "bad places counted: " + std::to_string(m.bad_points));
    check(m.lines[1].name == "Парк" && m.lines[1].parts.size() == 2 && m.lines[1].parts[0].size() == 4 && at(m.lines[1].parts[0][3], 51, 33),
          "a polygon's outline closed, its hole's too");
    check(m.lines[2].parts.size() == 2 && at(m.lines[2].parts[1][0], 51.02, 33.02) && m.lines[2].colour == 0xFF0000u, "gx:Track, its break");
    check(m.network_links == 1 && m.pictures == 1 && m.icons == 2, "not loaded, counted: " + std::to_string(m.network_links) + " " + std::to_string(m.pictures) + " "
                                                                       + std::to_string(m.icons));
}

void encodings() {
    // "Пост" in windows-1251, said and not said.
    const std::string body = "<gpx><wpt lat=\"51\" lon=\"33\"><name>\xCF\xEE\xF1\xF2</name></wpt></gpx>";
    for (const std::string head : {"<?xml version='1.0' encoding='Windows-1251'?>", "", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"}) {
        const auto read = read_geo_marks(head + body);
        check(read.ok() && read.marks->marks.at(0).name == "Пост", "windows-1251 after '" + head + "': " + read.error());
    }
    // UTF-16 with its mark and without, both byte orders; a character outside the first plane.
    const std::u16string wide = u"<?xml version=\"1.0\" encoding=\"UTF-16\"?><gpx><wpt lat=\"51\" lon=\"33\"><name>Пост \U0001F6A6</name></wpt></gpx>";
    for (const bool big : {false, true})
        for (const bool mark : {false, true}) {
            std::string bytes;
            const auto put = [&](const char16_t c) {
                const char high = static_cast<char>(c >> 8), low = static_cast<char>(c & 0xFF);
                bytes += big ? high : low;
                bytes += big ? low : high;
            };
            if (mark) put(0xFEFF);
            for (const char16_t c : wide) put(c);
            const auto read = read_geo_marks(bytes);
            check(read.ok() && read.marks->marks.at(0).name == "Пост \xF0\x9F\x9A\xA6", std::string("UTF-16 ") + (big ? "BE" : "LE") + ": " + read.error());
        }
    const auto marked = read_geo_marks("\xEF\xBB\xBF" + std::string(gpx));
    check(marked.ok() && marked.marks->marks.size() == 2, "UTF-8 with its mark");
    const auto other = read_geo_marks("<?xml version=\"1.0\" encoding=\"KOI8-R\"?>" + body);
    check(!other.ok() && other.problem == GeoMarksProblem::encoding && other.detail == "koi8-r", "an encoding not read is named: " + other.error());
}

void refused() {
    const auto is = [](const std::string_view text, const GeoMarksProblem problem, const std::size_t line, const std::string& what, const GeoMarksLimits& limits = {}) {
        const auto read = read_geo_marks(text, limits);
        check(!read.ok() && read.problem == problem && read.line == line && !read.error().empty(),
              what + ": problem " + std::to_string(static_cast<int>(read.problem)) + ", line " + std::to_string(read.line) + ", " + read.error());
    };
    is("", GeoMarksProblem::not_xml, 0, "an empty file");
    is("PNG and other bytes", GeoMarksProblem::not_xml, 0, "no XML");
    is("<?xml version=\"1.0\"?>\n<svg/>", GeoMarksProblem::not_marks, 2, "other XML");
    is("<gpx>\n<wpt lat=\"1\" lon=\"2\">\n</gpx>", GeoMarksProblem::wrong_end, 3, "an end of another element");
    is("<gpx>\n<wpt lat=\"1\" lon=\"2\"/>\n\n<trk><trkseg>", GeoMarksProblem::cut_short, 4, "cut short");
    is("<gpx>\n<wpt lat=\"1\" lon=\"2\"/>\n<wpt lat=\"1", GeoMarksProblem::broken_tag, 3, "cut short in a tag");
    is("<gpx>\n<wpt lat=1 lon=\"2\"/></gpx>", GeoMarksProblem::broken_tag, 2, "an attribute without quotes");
    is("<gpx>\n<!-- never ends </gpx>", GeoMarksProblem::broken_tag, 2, "a comment that never ends");
    is("<gpx>\n<name><![CDATA[never ends</name></gpx>", GeoMarksProblem::broken_tag, 2, "a CDATA section that never ends");
    is("<gpx><metadata/></gpx>", GeoMarksProblem::empty, 0, "nothing in it");
    is("<gpx><trk><trkseg><trkpt lat=\"1\" lon=\"2\"/></trkseg></trk></gpx>", GeoMarksProblem::empty, 0, "a line of one point");
    is("<kml><NetworkLink><Link><href>http://example.org/a.kml</href></Link></NetworkLink></kml>", GeoMarksProblem::only_links, 0, "only a link");
    std::string deep = "<kml>\n";
    for (int i = 0; i < 5000; ++i) deep += "<Folder>\n";
    is(deep, GeoMarksProblem::too_deep, 101, "5000 folders in folders");
    std::string many = "<gpx><trk><trkseg>\n";
    for (int i = 0; i < 50; ++i) many += "<trkpt lat=\"1\" lon=\"2\"/>\n";
    many += "</trkseg></trk></gpx>";
    is(many, GeoMarksProblem::too_many, 42, "too many points", {.points = 40});
    check(read_geo_marks(many, {.points = 50}).ok(), "as many as allowed");
    is(many, GeoMarksProblem::too_big, 0, "too big", {.bytes = 100});
}

// A document type with entities of entities (a "billion laughs"): passed
// over, its names left as they are written.
void a_document_type() {
    std::string text = "<?xml version=\"1.0\"?>\n<!DOCTYPE gpx [\n<!-- ]> --> <!ENTITY a \"ha]>\">\n";
    for (char c = 'b'; c <= 'z'; ++c) {
        text += std::string("<!ENTITY ") + c + " \"";
        for (int i = 0; i < 10; ++i) text += std::string("&") + static_cast<char>(c - 1) + ";";
        text += "\">\n";
    }
    text += "<!ENTITY file SYSTEM \"file:///C:/Windows/win.ini\">\n]>\n<gpx><wpt lat=\"51\" lon=\"33\"><name>&z;&file; &amp; &nbsp;A&B</name></wpt></gpx>";
    const auto read = read_geo_marks(text);
    check(read.ok(), "a document type: " + read.error());
    if (read.ok()) check(read.marks->marks.at(0).name == "&z;&file; & &nbsp;A&B", "its entities not expanded: " + read.marks->marks.at(0).name);
}

void files() {
    std::error_code ec;
    const auto folder = fs::temp_directory_path() / "openrts-geo-marks-test";
    fs::remove_all(folder, ec);
    fs::create_directories(folder, ec);
    {
        openrts::core::ZipWriter zip(folder / "a.kmz");
        zip.add("files/pin.png", "not a picture", {});
        zip.add("Doc.KML", kml, {});
        check(zip.finish(), "a .kmz made: " + zip.error());
    }
    const auto packed = read_geo_marks_file(folder / "a.kmz");
    check(packed.ok() && packed.marks->marks.size() == 3, "a .kmz: " + packed.error());
    {
        openrts::core::ZipWriter zip(folder / "b.kmz");
        zip.add("readme.txt", "x", {});
        check(zip.finish(), "another .kmz");
    }
    check(read_geo_marks_file(folder / "b.kmz").problem == GeoMarksProblem::no_kml, "a .kmz without a .kml");
    check(read_geo_marks_file(folder / "a.kmz", {.bytes = 900}).problem == GeoMarksProblem::too_big, "a .kml too big in its archive");
    check(read_geo_marks_file(folder / "none.gpx").problem == GeoMarksProblem::not_read, "no file");
    fs::remove_all(folder, ec);
}

} // namespace

int main() {
    a_gpx();
    a_kml();
    encodings();
    refused();
    a_document_type();
    files();
    if (failures == 0) std::cout << "geo_marks: ok\n";
    return failures == 0 ? 0 : 1;
}
