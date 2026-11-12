#include "toml_case.hpp"
#include "settings.hpp"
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
    b.width=c.integer(p+"width_cells",b.width,1,16384);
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
    s.tomlCase=true;
    s.project_name=c.str("name","Celeris");
    s.bathymetryFileName=resolve(file,c.str("domain.bathymetry_file"));
    require(bool(std::ifstream(s.bathymetryFileName)), "Cannot open "+s.bathymetryFileName);
    s.nx=c.integer("domain.nx",0,4,16380); s.ny=c.integer("domain.ny",0,4,16380);
    s.width=c.number("domain.width_m",0); s.length=c.number("domain.length_m",0);
    require(s.width>0 && s.length>0,"domain.width_m and domain.length_m must be positive");
    s.stillWaterElevation=c.number("domain.still_water_elevation_m",0);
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
    auto faults=c.str("deform.fault_file");
    if(s.okada_enabled) {
        readCsv(resolve(file,faults),{"lon_deg","lat_deg","strike_deg","dip_deg","rake_deg","length_m","width_m","depth_m","slip_m"},[&](const Record& r){
            OkadaSetting f; f.enabled=true;
            f.lon_deg=numeric(r,"lon_deg"); f.lat_deg=numeric(r,"lat_deg");
            f.strike_deg=numeric(r,"strike_deg"); f.dip_deg=numeric(r,"dip_deg"); f.rake_deg=numeric(r,"rake_deg");
            f.length_m=numeric(r,"length_m"); f.width_m=numeric(r,"width_m");
            f.depth_m=numeric(r,"depth_m"); f.slip_m=numeric(r,"slip_m");
            require(f.length_m>0 && f.width_m>0 && std::abs(f.lat_deg)<=90,"Invalid fault geometry");
            s.okada_faults.push_back(f);
        });
        require(!s.okada_faults.empty(),"Enabled Okada source has no faults");
    }
    boundary(c,file,"west",s.westBoundary,s.westIrrWaveFileName);
    boundary(c,file,"east",s.eastBoundary,s.eastIrrWaveFileName);
    boundary(c,file,"south",s.southBoundary,s.southIrrWaveFileName);
    boundary(c,file,"north",s.northBoundary,s.northIrrWaveFileName);
    auto gauges=c.str("gauges.locations_file");
    s.doLog=c.value("gauges.enabled",false);
    s.logStep=c.integer("gauges.log_step",100,1,2147483647);
    s.gaugeOutput=resolve(file,c.str("gauges.output_file","gauges.txt"));
    s.gaugesFilename=s.gaugeOutput;
    s.logPath=resolve(file,".");
    if(!gauges.empty()) {
        s.gaugesAreGeo=true;
        readCsv(resolve(file,gauges),{"Gauge Name","lon","lat"},[&](const Record& r){
            require(s.countOfGauges<InitSetting::MAX_NUM_GAUGE,"Too many gauges");
            auto name=r.at("Gauge Name");
            require(!name.empty() && name.find('\t')==std::string::npos,"Invalid gauge name");
            double lon=numeric(r,"lon"),lat=numeric(r,"lat");
            require(std::abs(lat)<=90,"Latitude outside [-90,90]");
            s.logGaugeLonLat[s.countOfGauges++]=GeoPoint(lon,lat);
            s.gaugeNames.push_back(name);
        });
    }
    require(!s.doLog || s.countOfGauges>0,"Enabled gauge output requires station rows");
    s.fullDomainLog=c.value("full_domain.enabled",false);
    s.fullDomainStep=c.integer("full_domain.log_step",100,1,2147483647);
    s.fullDomainOutput=resolve(file,c.str("full_domain.output_file","full_domain.txt"));
    s.saveMaxWave=c.value("max_eta.enabled",true);
    s.maxWavePrefix=resolve(file,c.str("max_eta.output_prefix","max_wave"));
    auto& v=s.graphics;
    v.verticalScale=c.number("graphics.vertical_scale",v.verticalScale);
    v.gridOn=c.value("graphics.show_grid",v.gridOn);
    v.gridScale=c.number("graphics.grid_scale",v.gridScale);
    v.skyboxType=c.integer("graphics.skybox",v.skyboxType,0,6);
    auto& surface=v.surfaceShading;
    surface.type=static_cast<ShadingOptions>(c.integer("graphics.surface_shading",surface.type,0,4));
    surface.shadingVariable=c.integer("graphics.shading_variable",surface.shadingVariable,0,6);
    surface.autoColormap=c.value("graphics.surface_auto_colormap",surface.autoColormap);
    surface.colormapMin=c.number("graphics.surface_min",surface.colormapMin);
    surface.colormapMax=c.number("graphics.surface_max",surface.colormapMax);
    v.terrainTexture.type=c.integer("graphics.terrain_texture",v.terrainTexture.type,0,8);
    v.terrainTexture.autoColormap=c.value("graphics.terrain_auto_colormap",v.terrainTexture.autoColormap);
    v.terrainTexture.colormapMin=c.number("graphics.terrain_min",v.terrainTexture.colormapMin);
    v.terrainTexture.colormapMax=c.number("graphics.terrain_max",v.terrainTexture.colormapMax);
    v.maximized=c.value("graphics.maximized",v.maximized);
    v.autoCam=c.value("camera.auto",v.autoCam);
    v.camera.fov=c.number("camera.fov_deg",v.camera.fov);
    v.camera.x=c.number("camera.x",v.camera.x); v.camera.y=c.number("camera.y",v.camera.y);
    v.camera.z=c.number("camera.z",v.camera.z); v.camera.pitch=c.number("camera.pitch",v.camera.pitch);
    v.camera.yaw=c.number("camera.yaw",v.camera.yaw);
    c.verify(*c.table);
}
