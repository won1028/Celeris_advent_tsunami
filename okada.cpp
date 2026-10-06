#include "okada.hpp"

#include <cmath>

namespace
{
    const double PI_OKADA  = 3.141592653589793238462643383279502884;
    const double EPS_OKADA = 1.0e-12;

    // 현재 Tohoku 입력처럼 lon/lat/depth가 fault center 기준이면 true.
    // 만약 나중에 입력자료가 "upper edge center + top depth" 기준이면 false로 바꾸면 됨.
    const bool OKADA_INPUT_IS_CENTER = true;
    const double OKADA_VERTICAL_SIGN = -1.0;
    const double OKADA_MIN_TOP_DEPTH_M = 200.0;

    inline double safe_log_arg(double v)
    {
        return (v <= EPS_OKADA) ? EPS_OKADA : v;
    }

    inline double safe_div_denom(double v)
    {
        if (std::fabs(v) >= EPS_OKADA) return v;
        return (v >= 0.0) ? EPS_OKADA : -EPS_OKADA;
    }

    inline double safe_atan2(double y, double x)
    {
        if (std::fabs(y) < EPS_OKADA && std::fabs(x) < EPS_OKADA) {
            return 0.0;
        }
        return std::atan2(y, x);
    }

    inline double safe_atan_ratio(double numerator, double denominator)
    {
        if (std::fabs(numerator) < EPS_OKADA && std::fabs(denominator) < EPS_OKADA) {
            return 0.0;
        }

        return std::atan(numerator / safe_div_denom(denominator));
    }

    inline bool bad_number(double v)
    {
        return !std::isfinite(v);
    }

    // Chinnery primitive for vertical displacement due to strike-slip component.
    // xi  : strike 방향 적분 변수
    // eta : dip 방향 적분 변수, 즉 p 또는 p-W
    // q   : 관측점별 고정 값
    double strike_slip_primitive(double xi, double eta, double q, double dip_rad)
    {
        const double sn = std::sin(dip_rad);
        const double cs = std::cos(dip_rad);
        const double cs_safe = safe_div_denom(cs);

        const double d_bar = eta * sn - q * cs;
        const double r = std::sqrt(xi * xi + eta * eta + q * q);

        const double tmp1 = safe_log_arg(r + d_bar);
        const double tmp2 = safe_log_arg(r + eta);

        const double a4 = 0.5 / cs_safe * (std::log(tmp1) - sn * std::log(tmp2));

        double f = -(d_bar * q / safe_div_denom(r * (r + eta))
                   + q * sn / safe_div_denom(r + eta)
                   + a4 * sn) / (2.0 * PI_OKADA);

        if (bad_number(f)) f = 0.0;
        return f;
    }

    // Chinnery primitive for vertical displacement due to dip-slip component.
    double dip_slip_primitive(double xi, double eta, double q, double dip_rad)
    {
        const double sn = std::sin(dip_rad);
        const double cs = std::cos(dip_rad);
        const double cs_safe = safe_div_denom(cs);

        const double d_bar = eta * sn - q * cs;
        const double r  = std::sqrt(xi * xi + eta * eta + q * q);
        const double xx = std::sqrt(xi * xi + q * q);

        const double num_a5 = eta * (xx + q * cs) + xx * (r + xx) * sn;
        const double den_a5 = xi * (r + xx) * cs;

        const double a5 = (1.0 / cs_safe) * safe_atan_ratio(num_a5, den_a5);

        double f = -(d_bar * q / safe_div_denom(r * (r + xi))
                   + sn * safe_atan_ratio(xi * eta, q * r)
                   - a5 * sn * cs) / (2.0 * PI_OKADA);

        // const double a5 = (1.0 / cs_safe) * safe_atan2(num_a5, den_a5);

        // double f = -(d_bar * q / safe_div_denom(r * (r + xi))
        //         + sn * safe_atan2(xi * eta, q * r)
        //         - a5 * sn * cs) / (2.0 * PI_OKADA);

        if (bad_number(f)) f = 0.0;
        return f;
    }
}

namespace okada
{
    double vertical_displacement(double x_m, double y_m, const OkadaSetting& param)
    {
        if (!param.enabled) return 0.0;
        if (param.length_m <= 0.0f) return 0.0;
        if (param.width_m  <= 0.0f) return 0.0;
        if (param.slip_m   == 0.0f) return 0.0;

        const double dip_rad    = static_cast<double>(param.dip_deg)    * PI_OKADA / 180.0;
        const double rake_rad   = static_cast<double>(param.rake_deg)   * PI_OKADA / 180.0;
        const double strike_rad = static_cast<double>(param.strike_deg) * PI_OKADA / 180.0;

        const double sn = std::sin(dip_rad);
        const double cs = std::cos(dip_rad);

        const double L = static_cast<double>(param.length_m);
        const double W = static_cast<double>(param.width_m);
        const double halfL = 0.5 * L;
        const double halfW = 0.5 * W;

        const double slip = static_cast<double>(param.slip_m);
        const double ds = slip * std::cos(rake_rad);  // strike-slip component
        const double dd = slip * std::sin(rake_rad);  // dip-slip component

        const double x_strike = x_m * std::sin(strike_rad)
                              + y_m * std::cos(strike_rad);

        const double y_dip_center = x_m * std::cos(strike_rad)
                                  - y_m * std::sin(strike_rad);

        double d_top = static_cast<double>(param.depth_m);
        double y_dip_from_top = y_dip_center;

        if (OKADA_INPUT_IS_CENTER) {
            d_top = static_cast<double>(param.depth_m) - halfW * sn;
            y_dip_from_top = y_dip_center + halfW * cs;
        }

        if (d_top < OKADA_MIN_TOP_DEPTH_M) {
            d_top = OKADA_MIN_TOP_DEPTH_M;
        }

        // Okada coordinate
        const double p = y_dip_from_top * cs + d_top * sn;
        const double q = y_dip_from_top * sn - d_top * cs;

        // 중심 기준 length integration
        const double xi_plus  = x_strike + halfL;
        const double xi_minus = x_strike - halfL;

        // top edge 기준 width integration
        const double eta_top    = p;
        const double eta_bottom = p - W;

        const double f1 = strike_slip_primitive(xi_plus,  eta_top,    q, dip_rad);
        const double f2 = strike_slip_primitive(xi_plus,  eta_bottom, q, dip_rad);
        const double f3 = strike_slip_primitive(xi_minus, eta_top,    q, dip_rad);
        const double f4 = strike_slip_primitive(xi_minus, eta_bottom, q, dip_rad);

        const double g1 = dip_slip_primitive(xi_plus,  eta_top,    q, dip_rad);
        const double g2 = dip_slip_primitive(xi_plus,  eta_bottom, q, dip_rad);
        const double g3 = dip_slip_primitive(xi_minus, eta_top,    q, dip_rad);
        const double g4 = dip_slip_primitive(xi_minus, eta_bottom, q, dip_rad);

        double us = (f1 - f2 - f3 + f4) * ds;
        double ud = (g1 - g2 - g3 + g4) * dd;

        if (bad_number(us)) us = 0.0;
        if (bad_number(ud)) ud = 0.0;

        if (std::fabs(us) <= EPS_OKADA) us = 0.0;
        if (std::fabs(ud) <= EPS_OKADA) ud = 0.0;

        return OKADA_VERTICAL_SIGN * (us + ud);
    }
}