#include "toml_case.hpp"
#include "settings.hpp"
#include "video_timing.hpp"
#include <limits>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <cstdlib>
#include <cerrno>
#include "cpptoml/cpptoml.h"

namespace {
void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

class Config {
public:
    explicit Config(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        require(bool(in), "Cannot open " + path);
        char bom[3];
        in.read(bom, 3);
        if (in.gcount()!=3 || std::string(bom,3)!="\xef\xbb\xbf") {
            in.clear();
            in.seekg(0);
        }
        table=cpptoml::parser(in).parse();
    }
    explicit Config(std::shared_ptr<cpptoml::table> item) : table(item) {}
    template<class F> void records(const std::string& key, F read) {
        if (!table->contains_qualified(key)) return;
        auto rows = table->get_table_array_qualified(key);
        require(bool(rows), "Expected [[" + key + "]]");
        used.insert(key);
        for (const auto& row : *rows) {
            Config item(row);
            read(item);
            item.verify(*row);
        }
    }
    template<class T> T value(const std::string& key, T fallback) {
        if (!table->contains_qualified(key)) return fallback;
        used.insert(key);
        auto v = table->get_qualified_as<T>(key);
        require(bool(v), "Wrong TOML type for " + key);
        return *v;
    }
    std::string str(const std::string& key, const std::string& fallback = "") {
        return value(key, fallback);
    }
    double number(const std::string& key, double fallback) {
        double n = value<double>(key, fallback);
        require(std::isfinite(n) && std::abs(n) <= std::numeric_limits<float>::max(), "Invalid number: " + key);
        return n;
    }
    int integer(const std::string& key, int fallback, int lo, int hi) {
        auto n = value<int64_t>(key, fallback);
        require(n >= lo && n <= hi, "Out of range: " + key);
        return static_cast<int>(n);
    }
    void verify(const cpptoml::table& t, std::string prefix = "") const {
        for (const auto& entry : t) {
            auto key = prefix + entry.first;
            if (entry.second->is_table()) verify(*entry.second->as_table(), key + ".");
            else require(used.count(key) != 0, "Unknown TOML setting: " + key);
        }
    }
    std::shared_ptr<cpptoml::table> table;
private:
    std::set<std::string> used;
};

std::string resolve(const std::string& file, const std::string& path) {
    require(!path.empty(), "Empty input/output path");
    if (path[0]=='/' || path[0]=='\\' || (path.size()>1 && path[1]==':')) return path;
    return file.substr(0, file.find_last_of("/\\")+1) + path;
}

// Output filenames, including legacy absolute paths, are placed under the
// configured result directory. Inputs still use resolve() unchanged.
std::string outputName(const std::string& directory, const std::string& name) {
    const auto basename = name.substr(name.find_last_of("/\\") + 1);
    require(!basename.empty() && basename != "." && basename != ".." &&
            basename.find(':') == std::string::npos, "Invalid output filename: " + name);
    return directory + "/" + basename;
}

std::string trim(const std::string& s) {
    auto i = s.find_first_not_of(" \t\r\n");
    return i == std::string::npos ? "" : s.substr(i, s.find_last_not_of(" \t\r\n")-i+1);
}

// CSV records are single-line. Doubled quotes escape a quote in a quoted field.
std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> out;
    size_t i=0;
    for (;;) {
        std::string field;
        if (i < line.size() && line[i]=='"') {
            ++i;
            for (;;) {
                require(i < line.size(), "Unterminated quoted CSV field");
                char c=line[i++];
                if (c!='"') { field+=c; continue; }
                if (i==line.size() || line[i]!='"') break;
                ++i; field+='"';
            }
            while (i<line.size() && line[i]==' ') ++i;
        } else {
            auto end=line.find(',',i);
            field=line.substr(i,end-i);
            require(field.find('"')==std::string::npos,"Unexpected quote in CSV");
            i=end==std::string::npos ? line.size() : end;
        }
        out.push_back(trim(field));
        if (i==line.size()) return out;
        require(line[i++]==',',"Expected comma after CSV field");
    }
}

using Record = std::map<std::string,std::string>;
template<class F> void readCsv(const std::string& path, const std::vector<std::string>& required, F accept) {
    std::ifstream in(path);
    require(bool(in), "Cannot open " + path);
    std::string line;
    size_t row=0;
    std::vector<std::string> header;
    try {
        while (std::getline(in,line)) {
            ++row;
            if (row==1 && line.compare(0,3,"\xef\xbb\xbf")==0) line.erase(0,3);
            if (!line.empty() && line.back()=='\r') line.pop_back();
            if (trim(line).empty()) continue;
            auto cells=fields(line);
            if (header.empty()) {
                header=cells;
                std::set<std::string> cols(header.begin(),header.end());
                require(cols.size()==header.size(),"Duplicate CSV column");
                for (auto& key:required) require(cols.count(key)!=0,"Missing column " + key);
                continue;
            }
            require(cells.size()==header.size(),"CSV column count mismatch");
            Record record;
            for (size_t k=0;k<header.size();++k) record.emplace(header[k],cells[k]);
            accept(record);
        }
        require(!header.empty() && !in.bad(),"Empty or unreadable CSV");
    } catch(const std::exception& e) { throw std::runtime_error(path + ":" + std::to_string(row) + ": " + e.what()); }
}
double numeric(const Record& row,const char* key) {
    const auto& s=row.at(key);
    char* end=nullptr;
    errno=0;
    double n=std::strtod(s.c_str(),&end);
    require(!s.empty() && *end=='\0' && errno!=ERANGE && std::isfinite(n) &&
            std::abs(n)<=std::numeric_limits<float>::max(), std::string("Invalid ") + key);
    return n;
}

void boundary(Config& c,const std::string& file,const std::string& side,BoundarySetting& b,std::string& irreg) {
    auto p="boundary."+side+".";
    b.type=c.str(p+"type",b.type);
    require(b.type=="Solid" || b.type=="Sponge" || b.type=="Periodic" || b.type=="SineWave" ||
            b.type=="IrregularWaves" || b.type=="UniformTimeSeries","Unknown boundary type: "+b.type);
    b.width=c.integer(p+"width_cells",b.width,0,16384);
    b.waterLevel=c.number(p+"sea_level_m",b.waterLevel);
    if(b.type=="SineWave") {
        b.sineWaveSetting.amplitude=c.number(p+"amplitude_m",0);
        b.sineWaveSetting.period=c.number(p+"period_s",0);
        require(b.sineWaveSetting.period>0,p+"period_s must be positive");
        b.sineWaveSetting.theta=c.number(p+"direction_deg",0)*0.0174532925199433;
    } else if(b.type=="UniformTimeSeries" || b.type=="IrregularWaves") {
        auto path=resolve(file,c.str(p+"file"));
        require(bool(std::ifstream(path)),"Cannot open "+path);
        if(b.type=="IrregularWaves") irreg=path;
        else b.uniformTimeSeries.fileName=path;
    }
    b.hasChanged=true;
}
}

void readTomlCase(const std::string& file, InitSetting& s) {
    Config c(file);
    s.debugEnabled=c.value("debug.enabled",false);
    s.tomlCase=true;
    c.str("name"); // Accept the key in older case files.
    const auto basename = file.substr(file.find_last_of("/\\") + 1);
    s.project_name = basename.substr(0, basename.find_last_of('.'));
    const auto bathy=c.str("domain.bathymetry_file");
    if (!bathy.empty()) {
        s.bathymetryFileName=resolve(file,bathy);
        require(bool(std::ifstream(s.bathymetryFileName)), "Cannot open "+s.bathymetryFileName);
    }
    s.nx=c.integer("domain.nx",s.nx,4,16380); s.ny=c.integer("domain.ny",s.ny,4,16380);
    s.width=c.number("domain.width_m",s.width); s.length=c.number("domain.length_m",s.length);
    require(s.width>0 && s.length>0,"domain.width_m and domain.length_m must be positive");
    for (const char* key : {"domain.minlon","domain.minlat","domain.dlon","domain.dlat"})
        if (c.table->contains_qualified(key)) s.hasDomainGeo = true;
    if (s.hasDomainGeo) {
        for (const char* key : {"domain.nx","domain.ny","domain.minlon","domain.minlat","domain.dlon","domain.dlat"})
            require(c.table->contains_qualified(key), std::string("Missing TOML setting: ") + key);
        s.minLonDeg = c.number("domain.minlon",0);
        s.minLatDeg = c.number("domain.minlat",0);
        s.dLonDeg = c.number("domain.dlon",0);
        s.dLatDeg = c.number("domain.dlat",0);
        require(s.dLonDeg > 0 && s.dLatDeg > 0, "Domain increments must be positive degrees");
        const double lonSpan = (s.nx-1) * s.dLonDeg;
        const double latSpan = (s.ny-1) * s.dLatDeg;
        require(lonSpan <= 360.0 + 1e-9 && s.minLatDeg >= -90 && s.minLatDeg + latSpan <= 90.0 + 1e-9,
                "Geographic domain extends beyond valid latitude or spans more than 360 degrees");
        const double metresPerDegree = 6378137.0 * std::acos(-1.0) / 180.0;
        s.width = static_cast<float>(metresPerDegree * lonSpan);
        s.length = static_cast<float>(metresPerDegree * latSpan);
    }
    s.stillWaterElevation=c.number("domain.still_water_elevation_m",0);
    auto inputPath = [&](const std::string& key, std::string& destination) {
        auto path = c.str(key);
        if (path.empty()) return;
        destination = resolve(file, path);
        require(bool(std::ifstream(destination)), "Cannot open " + destination);
    };
    if (c.table->contains("hotstart")) {
        require(!c.table->contains_qualified("domain.hot_start_file"),
                "Choose [hotstart] or domain.hot_start_file");
        const auto path = c.str("hotstart.hotstart_file");
        if (c.value("hotstart.enabled", false)) {
            require(!path.empty(), "Enabled hot start requires hotstart.hotstart_file");
            inputPath("hotstart.hotstart_file", s.initWFileName);
        } else {
            s.initWFileName = "NA";
        }
    } else {
        inputPath("domain.hot_start_file", s.initWFileName);
    }
    inputPath("wavemaker.file", s.WaveMakerFileName);
    s.XAXIS = c.integer("wavemaker.x_axis", s.XAXIS, 0, 1);
    s.YAXIS = c.integer("wavemaker.y_axis", s.YAXIS, 0, 1);
    s.NStart = c.number("wavemaker.start", s.NStart);
    s.NEnd = c.number("wavemaker.end", s.NEnd);
    s.delta_width = c.number("wavemaker.delta_width", s.delta_width);
    auto& tide = s.tideSurgeSLR;
    tide.autoValue = c.value("tide_surge_slr.auto", tide.autoValue);
    tide.minValue = c.number("tide_surge_slr.min_m", tide.minValue);
    tide.maxValue = c.number("tide_surge_slr.max_m", tide.maxValue);
    tide.setValue = c.number("tide_surge_slr.set_m", tide.setValue);
    s.exponential_moving_average_alpha = c.number("model.exponential_moving_average_alpha",
                                                  s.exponential_moving_average_alpha);
    c.records("solitary_waves", [&](Config& wave) {
        require(s.countOfSolitons < InitSetting::MAX_NUM_SOLITARY, "Too many solitary waves");
        const double h = wave.number("height_m", 0);
        const double theta = wave.number("direction_deg", 0) * 0.0174532925199433;
        const double x = wave.number("x_m", 0), y = wave.number("y_m", 0);
        s.solitons[s.countOfSolitons++] = Soliton(h, theta, x, y, wave.number("length_m", 1e30f));
    });
    auto model=c.str("model.type","NLSW"), grid=c.str("model.grid","Spherical");
    require(model=="NLSW" || model=="BSNQ","Unknown model.type");
    require(grid=="Spherical" || grid=="Cartesian","Unknown model.grid");
    s.isBoussinesq=model=="BSNQ"; s.isCartesianGrid=grid=="Cartesian";
    s.timestep=c.number("model.timestep_s",s.timestep);
    s.simulationTime=c.number("model.simulation_time_s",s.simulationTime);
    s.epsilon=c.number("model.epsilon",s.epsilon); s.theta=c.number("model.theta",s.theta);
    require(s.timestep>0 && s.epsilon>0,"timestep_s and epsilon must be positive");
    s.correctionStepsNum=c.integer("model.correction_steps",s.correctionStepsNum,0,1000000);
    s.timesteps_per_frame=c.integer("model.timesteps_per_frame",s.timesteps_per_frame,1,1000000);
    s.time_scheme=c.value("model.adaptive",false)?predictor_adaptive:predictor;
    auto friction=c.str("model.friction","Manning");
    require(friction=="Manning" || friction=="Quadratic","Unknown model.friction");
    s.isManning=friction=="Manning";
    s.friction=c.number("model.friction_coefficient",s.friction);
    auto& g=s.gaussianHump;
    g.enabled=c.value("gaussian_hump.enabled",false);
    g.lon_deg=c.number("gaussian_hump.lon_deg",0); g.lat_deg=c.number("gaussian_hump.lat_deg",0);
    g.height_m=c.number("gaussian_hump.height_m",0); g.diameter_m=c.number("gaussian_hump.diameter_m",0);
    require(!g.enabled || g.diameter_m>0,"Enabled Gaussian hump requires positive diameter_m");
    s.okada_enabled=c.value("deform.enabled",false);
    require(c.str("deform.model","Okada")=="Okada","Unknown deformation model");
    const auto backend = c.str("deform.backend","gpu");
    require(backend=="gpu" || backend=="cpu", "deform.backend must be gpu or cpu");
    s.okadaGpu = backend=="gpu";
    s.okadaBottomDeform = c.value("deform.bottom_deform",false);
    auto faults=c.str("deform.fault_file");
    if(s.okada_enabled && !faults.empty()) {
        readCsv(resolve(file,faults),{"lon_deg","lat_deg","strike_deg","dip_deg","rake_deg","length_m","width_m","depth_m","slip_m"},[&](const Record& r){
            OkadaSetting f; f.enabled=true;
            if (r.count("rupture_time_s")) f.rupture_time_s=numeric(r,"rupture_time_s");
            require(f.rupture_time_s>=0, "Negative rupture_time_s");
            f.lon_deg=numeric(r,"lon_deg"); f.lat_deg=numeric(r,"lat_deg");
            f.strike_deg=numeric(r,"strike_deg"); f.dip_deg=numeric(r,"dip_deg"); f.rake_deg=numeric(r,"rake_deg");
            f.length_m=numeric(r,"length_m"); f.width_m=numeric(r,"width_m");
            f.depth_m=numeric(r,"depth_m"); f.slip_m=numeric(r,"slip_m");
            require(f.length_m>0 && f.width_m>0 && std::abs(f.lat_deg)<=90,"Invalid fault geometry");
            s.okada_faults.push_back(f);
        });
    }
    c.records("deform.faults", [&](Config& row) {
        require(faults.empty(), "Choose fault_file or [[deform.faults]]");
        OkadaSetting f;
        f.enabled = true;
        f.rupture_time_s = row.number("rupture_time_s",0);
        require(f.rupture_time_s>=0, "Negative rupture_time_s");
        f.lon_deg = row.number("lon_deg", 0); f.lat_deg = row.number("lat_deg", 0);
        f.strike_deg = row.number("strike_deg", 0); f.dip_deg = row.number("dip_deg", 90);
        f.rake_deg = row.number("rake_deg", 0); f.slip_m = row.number("slip_m", 0);
        f.length_m = row.number("length_m", 0); f.width_m = row.number("width_m", 0);
        f.depth_m = row.number("depth_m", 0);
        require(f.length_m>0 && f.width_m>0 && std::abs(f.lat_deg)<=90, "Invalid fault geometry");
        s.okada_faults.push_back(f);
    });
    require(!s.okada_enabled || !s.okada_faults.empty(), "Enabled Okada source has no faults");
    boundary(c,file,"west",s.westBoundary,s.westIrrWaveFileName);
    boundary(c,file,"east",s.eastBoundary,s.eastIrrWaveFileName);
    boundary(c,file,"south",s.southBoundary,s.southIrrWaveFileName);
    boundary(c,file,"north",s.northBoundary,s.northIrrWaveFileName);
    // Keep all output controls under [output], while accepting older TOML
    // section names. Reject mixed definitions for the same output.
    auto outputSection = [&](const std::string& section, const std::string& legacy) {
        const std::string grouped = "output." + section;
        const bool hasGrouped = c.table->contains_qualified(grouped);
        require(!hasGrouped || !c.table->contains(legacy),
                "Choose [" + grouped + "] or [" + legacy + "]");
        const std::string key = hasGrouped ? grouped : legacy;
        require(!c.table->contains_qualified(key) || bool(c.table->get_table_qualified(key)),
                "Expected [" + key + "]");
        return key + ".";
    };
    const std::string gauge = outputSection("gauges", "gauges");
    auto gauges=c.str(gauge+"locations_file");
    const bool loggingEnabled = c.value("output.enabled", true);
    s.videoEnabled = c.value("output.video.enabled", false) && loggingEnabled;
    s.videoFps = c.integer("output.video.fps", 24, 1, 120);
    const double videoBitrateMbps = c.number("output.video.bitrate_mbps", 0);
    const double videoBitrateBps = videoBitrateMbps * 1000000.0;
    require(videoBitrateMbps >= 0 && (videoBitrateMbps == 0 || videoBitrateBps >= 1) &&
            videoBitrateBps <= double(std::numeric_limits<std::uint32_t>::max()),
            "Invalid output.video.bitrate_mbps: use 0 for auto or a positive bitrate within UINT32 range");
    s.videoBitrateBps = static_cast<std::uint32_t>(std::llround(videoBitrateBps));
    s.videoResolution = c.integer("output.video.resolution", 1080, 0, 2160);
    require(s.videoResolution == 0 || s.videoResolution == 720 || s.videoResolution == 1080 ||
            s.videoResolution == 1440 || s.videoResolution == 2160,
            "output.video.resolution must be 0, 720, 1080, 1440 or 2160");
    s.videoSpeedup = c.value("output.video.speedup", false);
    s.videoLengthSeconds = c.number("output.video.vid_length_s", 60);
    require(s.videoLengthSeconds > 0, "output.video.vid_length_s must be positive");
    if (s.videoEnabled && s.videoSpeedup) {
        require(s.simulationTime > 0, "Video speedup requires a finite positive model.simulation_time_s");
        VideoTiming::frameCount(unsigned(s.videoFps),s.videoLengthSeconds);
    }
    s.doLog=c.value(gauge+"enabled",false);
    s.logStep=c.integer(gauge+"log_step",100,1,2147483647);
    auto directory = c.str("output.directory", "output");
    // Older cases commonly used "." to scatter results next to the input.
    if (directory.empty() || directory == "." || directory == "./" || directory == ".\\")
        directory = "output";
    s.logPath = resolve(file, directory);
    while (s.logPath.size() > 1 && (s.logPath.back() == '/' || s.logPath.back() == '\\') &&
           !(s.logPath.size()==3 && s.logPath[1]==':'))
        s.logPath.pop_back();
    auto timeAxis = c.str("output.time_axis_prefix");
    if (!timeAxis.empty()) s.sharedTimePrefix = outputName(s.logPath,timeAxis);
    const bool groupedRanges = bool(c.table->get_table_qualified("output.ranges"));
    const bool rangesEnabled = !groupedRanges || c.value("output.ranges.enabled", false);
    const auto stepKey = groupedRanges ? "output.ranges.log_step" : "output.range_log_step";
    s.rangeLogStep = c.integer(stepKey,s.logStep,1,2147483647);
    s.rangeHuHv = c.value(groupedRanges ? "output.ranges.huhv" : "output.range_huhv",false);
    c.records(groupedRanges ? "output.ranges.regions" : "output.ranges", [&](Config& range) {
        require(s.countOfRanges < InitSetting::MAX_NUM_RANGE, "Too many output ranges");
        const auto legacyName = range.str("output_file","range.bin");
        const bool named = range.table->contains("range_name");
        const auto name = range.str("range_name");
        if (named) {
            // A range name is a filename prefix, not an output path.
            require(!name.empty() && name.back() != '.' && name.back() != ' ' &&
                    name.find_first_of("<>:\"/\\|?*") == std::string::npos &&
                    std::none_of(name.begin(),name.end(),[](unsigned char c){return c<32;}),
                    "Invalid range_name: "+name);
        }
        const std::string path = outputName(s.logPath,named ? name+".bin" : legacyName);
        const bool geo = range.table->contains("lon_min") || range.table->contains("lon_max") ||
                         range.table->contains("lat_min") || range.table->contains("lat_max");
        if (geo) {
            Range r(path,Point(0,0),Point(0,0));
            r.geographic = true;
            r.lonMin = range.number("lon_min",0);
            r.lonMax = range.number("lon_max",0);
            r.latMin = range.number("lat_min",0);
            r.latMax = range.number("lat_max",0);
            if (!rangesEnabled || !loggingEnabled) return;
            for (const char* key : {"lon_min","lon_max","lat_min","lat_max"})
                require(range.table->contains(key),std::string("Missing range setting: ")+key);
            require(r.lonMin<=r.lonMax && r.latMin<=r.latMax &&
                    r.latMin>=-90 && r.latMax<=90,"Invalid geographic range bounds");
            s.logRange[s.countOfRanges++] = r;
        } else {
            const int x0 = range.integer("x_min",0,0,s.nx+3);
            const int y0 = range.integer("y_min",0,0,s.ny+3);
            const int x1 = range.integer("x_max",x0,x0,s.nx+3);
            const int y1 = range.integer("y_max",y0,y0,s.ny+3);
            if (!rangesEnabled || !loggingEnabled) return;
            require(x0>=2 && y0>=2 && x1<=s.nx+1 && y1<=s.ny+1,
                    "Range must exclude ghost cells");
            s.logRange[s.countOfRanges++] = Range(path,Point(x0,y0),Point(x1,y1));
        }
    });
    if (groupedRanges && rangesEnabled && loggingEnabled)
        require(s.countOfRanges > 0, "Enabled range output requires [[output.ranges.regions]]");
    if (!rangesEnabled) s.countOfRanges = 0;
    c.str(gauge+"output_file"); // accept old TOML key; output name is fixed
    s.gaugeOutput=outputName(s.logPath,"gauges_ts.csv");
    s.gaugesFilename=s.gaugeOutput;
    const auto coords = c.str(gauge+"coordinates","lonlat");
    require(coords=="lonlat" || coords=="grid", gauge+"coordinates must be lonlat or grid");
    // Keep stations available for display even when recording is disabled.
    // A missing CSV is only an error when recording is enabled.
    if(!gauges.empty() && ((s.doLog && loggingEnabled) || bool(std::ifstream(resolve(file,gauges))))) {
        s.gaugesAreGeo = coords=="lonlat";
        const std::vector<std::string> columns = {"Gauge Name", s.gaugesAreGeo?"lon":"i", s.gaugesAreGeo?"lat":"j"};
        readCsv(resolve(file,gauges),columns,[&](const Record& r){
            require(s.countOfGauges<InitSetting::MAX_NUM_GAUGE,"Too many gauges");
            auto name=r.at("Gauge Name");
            require(!name.empty() && name.find('\t')==std::string::npos,"Invalid gauge name");
            const int id = s.countOfGauges++;
            if (s.gaugesAreGeo) {
                double lon=numeric(r,"lon"),lat=numeric(r,"lat");
                require(std::abs(lat)<=90,"Latitude outside [-90,90]");
                s.logGaugeLonLat[id]=GeoPoint(lon,lat);
            } else {
                const double i=numeric(r,"i"), j=numeric(r,"j");
                require(i==std::floor(i) && j==std::floor(j) && i>=0 && j>=0 &&
                        i<=s.nx+3 && j<=s.ny+3, "Invalid gauge texture index");
                s.logGauges[id]=Point(static_cast<int>(j), static_cast<int>(i));
            }
            s.gaugeNames.push_back(name);
        });
    }
    c.records(gauge+"stations", [&](Config& row) {
        require(gauges.empty(), "Choose locations_file or [[" + gauge + "stations]]");
        require(s.countOfGauges<InitSetting::MAX_NUM_GAUGE, "Too many gauges");
        const int id=s.countOfGauges++;
        auto name=row.str("name","G"+std::to_string(id+1));
        require(!name.empty() && name.find_first_of("\t\r\n")==std::string::npos,"Invalid station name");
        s.gaugeNames.push_back(name);
        s.gaugesAreGeo=coords=="lonlat";
        if (s.gaugesAreGeo) {
            const double lon=row.number("lon", std::numeric_limits<double>::quiet_NaN());
            const double lat=row.number("lat", std::numeric_limits<double>::quiet_NaN());
            require(std::abs(lat)<=90, "Invalid station latitude");
            s.logGaugeLonLat[id]=GeoPoint(lon,lat);
        } else {
            const int i=row.integer("i",-1,0,s.nx+3), j=row.integer("j",-1,0,s.ny+3);
            s.logGauges[id]=Point(j,i);
        }
    });
    s.doLog = s.doLog && loggingEnabled;
    // An empty station list is valid: gauges can be placed during the run.
    const std::string full = outputSection("full", "full_domain");
    s.fullDomainLog=c.value(full+"enabled",false) && loggingEnabled;
    if (!loggingEnabled) {
        s.countOfRanges = 0;
        s.sharedTimePrefix.clear();
    }
    s.fullDomainStep=c.integer(full+"log_step",100,1,2147483647);
    s.fullDomainHuHv=c.value(full+"huhv",false);
    c.str(full+"output_file"); // accept old TOML key; output name is fixed
    s.fullDomainOutput=outputName(s.logPath,"output_full.bin");
    s.saveInitialEta=c.value(outputSection("eta_init", "eta_init")+"enabled",true);
    s.saveMaxWave=c.value(outputSection("eta_max", "eta_max")+"enabled",true);
    auto& v=s.graphics;
    v.verticalScale=c.number("graphics.vertical_scale",v.verticalScale);
    v.gridOn=c.value("graphics.show_grid",v.gridOn);
    v.gridScale=c.number("graphics.grid_scale",v.gridScale);
    v.skyboxType=c.integer("graphics.skybox",v.skyboxType,0,6);
    auto& surface=v.surfaceShading;
    surface.type=NormalizeSurfaceShading(c.integer("graphics.surface_shading",surface.type,PHOTOREALISTIC,VIK_COLORMAP));
    surface.transparency=ClampWaterTransparency(static_cast<float>(c.number("graphics.water_transparency",surface.transparency)));
    surface.shadingVariable=c.integer("graphics.shading_variable",surface.shadingVariable,0,6);
    // Accept the legacy flag for old cases; surface limits always use min/max.
    surface.autoColormap=c.value("graphics.surface_auto_colormap",surface.autoColormap);
    surface.colormapMin=c.number("graphics.surface_min",surface.colormapMin);
    surface.colormapMax=c.number("graphics.surface_max",surface.colormapMax);
    v.terrainTexture.type=NormalizeTerrainTexture(c.integer("graphics.terrain_texture",v.terrainTexture.type,0,TERRAIN_CUSTOM));
    v.terrainTexture.autoColormap=c.value("graphics.terrain_auto_colormap",v.terrainTexture.autoColormap);
    v.terrainTexture.colormapMin=c.number("graphics.terrain_min",v.terrainTexture.colormapMin);
    v.terrainTexture.colormapMax=c.number("graphics.terrain_max",v.terrainTexture.colormapMax);
    v.maximized=c.value("graphics.maximized",v.maximized);
    v.autoCam=c.value("camera.auto",v.autoCam);
    v.camera.fov=c.number("camera.fov_deg",v.camera.fov);
    v.camera.x=c.number("camera.x",v.camera.x); v.camera.y=c.number("camera.y",v.camera.y);
    v.camera.z=c.number("camera.z",v.camera.z); v.camera.pitch=c.number("camera.pitch",v.camera.pitch);
    v.camera.yaw=c.number("camera.yaw",v.camera.yaw);
    surface.autoInundationDepth = c.value("graphics.inundation_auto", surface.autoInundationDepth);
    surface.showInundatedArea = c.value("graphics.show_inundation", surface.showInundatedArea);
    surface.drylandDepthOfInundation = c.number("graphics.inundation_depth_m", surface.drylandDepthOfInundation);
    surface.maxInundation = c.number("graphics.inundation_max_m", surface.maxInundation);
    v.lighting.ambientLight = c.number("graphics.ambient", v.lighting.ambientLight);
    v.lighting.sun_altitude = c.number("graphics.sun_altitude_deg", v.lighting.sun_altitude);
    v.lighting.sun_azimuth = c.number("graphics.sun_azimuth_deg", v.lighting.sun_azimuth);
    v.fresnelCoef = c.number("graphics.fresnel_coefficient", v.fresnelCoef);
    v.refractive_index = c.number("graphics.refractive_index", v.refractive_index);
    v.att_1 = c.number("graphics.attenuation_1", v.att_1);
    v.att_2 = c.number("graphics.attenuation_2", v.att_2);
    c.verify(*c.table);
}
