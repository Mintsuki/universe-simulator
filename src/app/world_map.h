// The map window: a flat map of a rocky world in several views (physical, elevation,
// drainage basins, rivers, temperature, moisture, climate, plates, weather), with the
// longest rivers, largest basins and lakes and other facts beside it.
#pragma once

#include "core/math.h"
#include "gl/gl.h"
#include "planet/macro.h"
#include "planet/weather.h"
#include <atomic>
#include <memory>
#include <string>
#include <vector>

class StarSystem;
class PlanetRenderer;
struct Body;

class WorldMap {
public:
    enum View { Physical, Elevation, Basins, Rivers, Temperature, Moisture, Climate, Plates, Weather, VIEWS };
    static const char* viewName(int v);

    // What the window needs of the world this frame.
    struct Context {
        const StarSystem* sys;
        int body;          // index in it
        PlanetRenderer* planets;
        double simTime;
        dvec3 camera;      // in the body's rotating frame (m from its centre)
        dvec3 heading;     // where the camera looks, same frame
        std::string clock; // the date and time
    };
    // Where the user asked to be taken.
    struct Travel {
        bool wanted = false;
        double lat = 0, lon = 0; // degrees
    };

    bool visible = false;
    int view = Physical;
    static bool mappable(const Body& b);
    // Draws the window while visible. Returns where to go, if asked to.
    Travel draw(const Context& c);
    // Centre (degrees) and how many times the whole world is enlarged.
    void look(double lat, double lon, double zoom);
    bool ready() const { return shownSerial_ == wantSerial_ && image_.id != 0; }

private:
    struct Ground {     // of one pixel
        float h, water, temp, moist, marsh, salt;
        int basin;      // -1 sea
        uint8_t plate;
        int8_t edge;
    };
    struct Region {
        double lon0 = 0, lat1 = 0, degPerPx = 1; // left and upper edge (degrees), scale
        int w = 0, h = 0;
        bool operator==(const Region&) const = default;
    };
    struct Job {
        Region region;
        std::shared_ptr<PlanetMacro> macro;
        std::vector<Ground> ground;
        std::atomic<bool> done{false};
        int serial = 0;
    };

    uint64_t body_ = 0;
    double lat_ = 0, lon_ = 0, zoom_ = 1; // of the middle
    std::shared_ptr<Job> job_, shown_;
    int wantSerial_ = 0, shownSerial_ = -1;
    Region wanted_;
    Texture image_;
    std::vector<uint8_t> pixels_;
    // What the picture was last coloured for.
    int colouredView_ = -1, colouredSerial_ = -1;
    bool colouredNow_ = false;
    dvec3 colouredSun_{0.0};
    std::vector<vec4> colouredSeason_;
    double colouredAt_ = -1e30;   // wall clock (s)
    // now: temperatures, snow, ice and plants as they are, not as they are over the year.
    bool now_ = true, night_ = true, clouds_ = false, grid_ = true, names_ = true, rivers_ = true, contours_ = true;
    int pickRiver_ = -1, pickBasin_ = -1, pickLake_ = -1;
    dvec3 highest_{0, 0, 1}, lowest_{0, 0, 1};
    float highestM_ = 0, lowestM_ = 0;
    // The weather over what the map shows, on a grid, and its picture to lay over the map.
    static constexpr int WX = 256;
    int weatherH_ = 0;
    Region weatherRegion_;
    std::vector<vec4> weather_, high_;
    std::vector<float> weatherTemp_;      // yearly mean on the ground there (C)
    std::vector<uint8_t> weatherWet_;
    Texture weatherTex_;
    double weatherTime_ = -1e30, weatherAsked_ = -1e30;
    bool weatherRain_ = false;            // the picture shows rain and storms, not only clouds
    // Night over the whole world, and how fast day and night go by (turns per frame, smoothed).
    static constexpr int NX = 512, NY = 256;
    Texture nightTex_;
    dvec3 nightSun_{0.0}, lastSun_{0.0};
    double nightRush_ = 0;

    void request(const Region& r, std::shared_ptr<PlanetMacro> m);
    void colour(const Context& c, const Body& b, const dvec3& sunB);
    // How far the ground stands from its yearly mean at the moment (C).
    float warmth(const Body& b, const Ground& g, const dvec3& d, double lat, const weather::Season* se, const dvec3& sunLag, double swing) const;
    void updateNight(const dvec3& sunB);
    void updateWeather(const Context& c, const Body& b, const PlanetMacro& m, const Region& seen);
    vec3 colourOf(const Body& b, const Ground& g, float temp) const;
    void findExtremes(const PlanetMacro& m);
    void legend(const Body& b, float width);
};
