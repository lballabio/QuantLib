/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Abdelmalik Berrada

 This file is part of QuantLib, a free-software/open-source library
 for financial quantitative analysts and developers - http://quantlib.org/

 QuantLib is free software: you can redistribute it and/or modify it
 under the terms of the QuantLib license.  You should have received a
 copy of the license along with this program; if not, please email
 <quantlib-dev@lists.sf.net>. The license is also available online at
 <https://www.quantlib.org/license.shtml>.

 This program is distributed in the hope that it will be useful, but WITHOUT
 ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 FOR A PARTICULAR PURPOSE.  See the license for more details.
*/

#include <ql/experimental/volatility/twofactorhestonsmileengine.hpp>
#include <ql/exercise.hpp>
#include <ql/instruments/payoffs.hpp>
#include <ql/math/expm1.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <utility>

namespace QuantLib {

    namespace {
        using Smile = TwoFactorHestonSmile;
        using Complex = std::complex<Real>;

        void checkFactor(const Smile::Factor& f) {
            QL_REQUIRE(std::isfinite(f.v0) && f.v0 >= 0.0 && std::isfinite(f.theta) &&
                       f.theta >= 0.0 && std::isfinite(f.kappa) && f.kappa > 0.0 &&
                       std::isfinite(f.sigma) && f.sigma >= 0.0 && std::abs(f.rho) <= 1.0,
                       "invalid CIR factor");
        }

        Size checkedOrder(Size order) {
            QL_REQUIRE(order >= 4, "at least four quadrature points per band required");
            return order;
        }

        bool stochasticVariance(const Smile::Factor& f) {
            return f.sigma > 0.0 && (f.v0 > 0.0 || f.theta > 0.0);
        }

        Real integratedVariance(const Smile::Factor& f, Time t) {
            return f.theta * t + (f.v0 - f.theta) * (-std::expm1(-f.kappa*t)) / f.kappa;
        }

        Complex factorExponent(const Smile::Factor& f, Complex z, Complex source, Time t) {
            if (!stochasticVariance(f))
                return integratedVariance(f, t) * source;
            const Real sigma2 = f.sigma * f.sigma;
            const Complex b = f.kappa - f.rho*f.sigma*z;
            const Complex d = std::sqrt(b*b - (2.0*sigma2)*source);
            const Complex r = (2.0*source)/(b+d);
            const Complex h = -expm1(-d*t);
            const Complex w = (0.5*sigma2)*r*h/d;
            const Complex B = source*h/(d*(1.0+w));
            const Complex A = f.kappa*f.theta*(r*t - (2.0/sigma2)*log1p(w));
            return A + f.v0*B;
        }

        std::pair<Time,Time> factorTimes(const std::vector<Smile::ClockInterval>& clocks,
                                         Time t) {
            Time slow = 0.0, fast = 0.0, left = 0.0;
            for (const auto& interval : clocks) {
                const Time duration = std::min(t, interval.end) - left;
                slow += duration * interval.slowRate;
                fast += duration * interval.fastRate;
                if (t <= interval.end)
                    return {slow, fast};
                left = interval.end;
            }
            return {slow + (t-left), fast + (t-left)};
        }

        void checkGrid(const Smile::MarginalGrid& g) {
            const Real tol = 2e-9; // normalized call prices may come from a constrained solver
            QL_REQUIRE(g.affineWeight >= 0.0 && g.affineWeight <= 1.0, "invalid affine weight");
            QL_REQUIRE(!g.times.empty() && g.strikes.size() >= 2 &&
                       g.calls.rows() == g.times.size() && g.calls.columns() == g.strikes.size(),
                       "inconsistent marginal grid dimensions");
            QL_REQUIRE(g.strikes.front() == 0.0 && g.strikes.back() >= 1.0,
                       "invalid normalized strike endpoints");
            for (Size k = 1; k < g.strikes.size(); ++k)
                QL_REQUIRE(std::isfinite(g.strikes[k]) && g.strikes[k] > g.strikes[k-1],
                           "normalized strikes must increase");
            for (Size j = 0; j < g.times.size(); ++j) {
                QL_REQUIRE(std::isfinite(g.times[j]) && g.times[j] > (j ? g.times[j-1] : 0.0),
                           "grid maturities must be positive and increasing");
                const auto row = g.calls.row_begin(j);
                QL_REQUIRE(std::abs(row[0]-1.0) <= tol &&
                           std::abs(row[g.strikes.size()-1]) <= tol, "invalid call endpoints");
                for (Size k = 0; k < g.strikes.size(); ++k) {
                    const Real call = row[k], x = g.strikes[k];
                    QL_REQUIRE(std::isfinite(call) && call >= std::max<Real>(0.0, 1.0-x)-tol &&
                               call <= 1.0+tol, "normalized call outside its bounds");
                    QL_REQUIRE(j == 0 || call+tol >= g.calls[j-1][k], "calendar crossing");
                    if (k > 0) {
                        const Real width = x-g.strikes[k-1];
                        QL_REQUIRE(call <= row[k-1]+tol && call >= row[k-1]-width-tol,
                                   "invalid call spread");
                    }
                    if (k > 0 && k+1 < g.strikes.size()) {
                        const Real w = (x-g.strikes[k-1])/(g.strikes[k+1]-g.strikes[k-1]);
                        QL_REQUIRE(call <= (1.0-w)*row[k-1]+w*row[k+1]+tol,
                                   "negative butterfly in call grid");
                    }
                }
            }
        }

        Real gridCall(const Smile::MarginalGrid& g, Time t, Real x) {
            if (x >= g.strikes.back())
                return 0.0;
            const Size k = std::upper_bound(g.strikes.begin(), g.strikes.end(), x)
                           - g.strikes.begin() - 1;
            const Real a = (x-g.strikes[k])/(g.strikes[k+1]-g.strikes[k]);
            auto slice = [&](Size j) -> Real {
                return (1.0-a)*g.calls[j][k] + a*g.calls[j][k+1];
            };
            const Size j = std::lower_bound(g.times.begin(), g.times.end(), t)-g.times.begin();
            if (j == g.times.size())
                return slice(j-1);
            const Time leftTime = j == 0 ? 0.0 : g.times[j-1];
            const Real leftCall = j == 0 ? std::max<Real>(1.0-x, 0.0) : slice(j-1);
            const Real w = (t-leftTime)/(g.times[j]-leftTime);
            return (1.0-w)*leftCall + w*slice(j);
        }
    }

    TwoFactorHestonSmile::TwoFactorHestonSmile(Factor slow, Factor fast, Jumps jumps,
                                               std::vector<ClockInterval> clocks,
                                               std::optional<MarginalGrid> grid, Size order)
    : slow_(slow), fast_(fast), jumps_(jumps), clocks_(std::move(clocks)),
      grid_(std::move(grid)), integration_(checkedOrder(order)) {
        checkFactor(slow_);
        checkFactor(fast_);
        QL_REQUIRE(std::isfinite(jumps_.temperedScale) && jumps_.temperedScale >= 0.0 &&
                   jumps_.activity > 1.0 && jumps_.activity < 2.0 &&
                   std::isfinite(jumps_.tempering) && jumps_.tempering > 0.0 &&
                   std::isfinite(jumps_.coxIntensity) && jumps_.coxIntensity >= 0.0 &&
                   std::isfinite(jumps_.markRate) && jumps_.markRate > 0.0,
                   "invalid jump parameters");
        Time previous = 0.0;
        for (const auto& interval : clocks_) {
            QL_REQUIRE(std::isfinite(interval.end) && interval.end > previous &&
                       std::isfinite(interval.slowRate) && interval.slowRate > 0.0 &&
                       std::isfinite(interval.fastRate) && interval.fastRate > 0.0,
                       "invalid factor clock");
            previous = interval.end;
        }
        if (grid_)
            checkGrid(*grid_);
    }

    Real TwoFactorHestonSmile::affinePrice(Option::Type type, Real forward, Real strike, Time t,
                                           DiscountFactor discount, Real eventVariance) const {
        const auto times = factorTimes(clocks_, t);
        if (!stochasticVariance(slow_) && !stochasticVariance(fast_) &&
            jumps_.temperedScale == 0.0 &&
            (jumps_.coxIntensity == 0.0 || (fast_.v0 == 0.0 && fast_.theta == 0.0))) {
            const Real var = integratedVariance(slow_, times.first) +
                             integratedVariance(fast_, times.second) + eventVariance;
            return blackFormula(type, strike, forward, std::sqrt(var), discount);
        }
        const Real c = jumps_.temperedScale, y = jumps_.activity, g = jumps_.tempering;
        const Real eta = jumps_.markRate, ell = jumps_.coxIntensity;
        const Real cj = c == 0.0 ? Real(0.0) : Real(c*std::tgamma(-y));
        const Real gPower = std::pow(g,y);
        const Real drift = gPower*std::expm1(y*std::log1p(1.0/g));
        const Real logStrike = std::log(strike)-std::log(forward);
        auto logMoment = [&](Real u) -> Complex {
            const Complex z(0.5, u);
            const Real a = -0.5*(u*u+0.25);
            const Complex fastSource = a + ell*(2.0*a)/((eta+1.0)*(eta+z));
            Complex result = factorExponent(slow_, z, a, times.first) +
                             factorExponent(fast_, z, fastSource, times.second) + eventVariance*a;
            if (c > 0.0)
                result += (t*cj)*(std::pow(g+z,y)-gPower-z*drift);
            return result;
        };
        // Match the Black transform on Re(z)=1/2 at zero frequency. Scaling the
        // frequency axis by its standard deviation also resolves low-volatility cases.
        const Real controlVariance = -8.0*logMoment(0.0).real();
        QL_REQUIRE(controlVariance > 0.0 && std::isfinite(controlVariance),
                   "invalid half-moment for the Black control variate");
        const Real controlStdDev = std::sqrt(controlVariance), scale = 4.0*controlStdDev;
        auto integrand = [&](Real x) -> Real {
            const Real u = x/scale, a = -0.5*(u*u+0.25);
            const Complex diff = std::exp(logMoment(u))-std::exp(a*controlVariance);
            const Real phase = logStrike*u;
            return (std::cos(phase)*diff.real()+std::sin(phase)*diff.imag()) /
                   (scale*(u*u+0.25));
        };
        auto tailSmall = [&](Real x) {
            const Real u = x/scale;
            return logMoment(u).real() < -36.0 && -0.5*(u*u+0.25)*controlVariance < -36.0;
        };
        auto bandIntegral = [&](Real left, Real right) -> Real {
            // Resolve the strike-dependent oscillation before applying Gauss-Legendre.
            const Real phase = (right-left)*std::abs(logStrike)/scale;
            const Real pieces = std::max<Real>(1.0, std::ceil(phase/(1.25*integration_.order())));
            QL_REQUIRE(pieces < 1000000, "Fourier phase exceeds quadrature resolution");
            const Size count = static_cast<Size>(pieces);
            const Real half = (right-left)/(2.0*count);
            Real sum = 0.0;
            for (Size i = 0; i < count; ++i) {
                const Real mid = left+(2.0*i+1.0)*half;
                sum += half*integration_([&](Real z) -> Real { return integrand(mid+half*z); });
            }
            return sum;
        };
        constexpr std::array<double,21> bands =
            {0, .125, .25, .625, 1, 2, 3, 5, 7, 11, 15, 23, 31, 47, 63, 95, 127, 191,
             255, 383, 511};
        Real integral = 0.0, left = 0.0;
        bool previousSmall = false;
        for (Size i = 1; ; ++i) {
            const Real right = i < bands.size() ? Real(bands[i]) : Real(2.0*left);
            integral += bandIntegral(left, right);
            const bool small = tailSmall(right);
            if (small && previousSmall)
                break;
            QL_REQUIRE(i < bands.size()+20, "Fourier tail failed to decay");
            previousSmall = small;
            left = right;
        }
        return blackFormula(type, strike, forward, controlStdDev, discount)
               - discount*std::sqrt(forward)*std::sqrt(strike)*integral/M_PI;
    }

    Real TwoFactorHestonSmile::price(Option::Type type, Real forward, Real strike, Time t,
                                     DiscountFactor discount, Real eventVariance) const {
        QL_REQUIRE(type == Option::Call || type == Option::Put, "invalid option type");
        QL_REQUIRE(std::isfinite(forward) && forward > 0.0 && std::isfinite(strike) &&
                   strike >= 0.0 && std::isfinite(t) && t >= 0.0 && std::isfinite(discount) &&
                   discount > 0.0 && std::isfinite(eventVariance) && eventVariance >= 0.0,
                   "invalid pricing inputs");
        if (t == 0.0 || strike == 0.0)
            return discount*std::max<Real>(int(type)*(forward-strike), 0.0);
        const Real w = grid_ ? grid_->affineWeight : Real(1.0);
        Real price = 0.0;
        if (w > 0.0)
            price = w*affinePrice(type, forward, strike, t, discount, eventVariance);
        if (w < 1.0) {
            const Real call = forward*gridCall(*grid_, t, strike/forward);
            const Real gridPrice = type == Option::Call ? call : Real(call+(strike-forward));
            price += (1.0-w)*discount*gridPrice;
        }
        QL_ENSURE(std::isfinite(price), "non-finite Fourier price");
        const Real lower = discount*std::max<Real>(int(type)*(forward-strike), 0.0);
        const Real upper = discount*(type == Option::Call ? forward : strike);
        const Real tol = 2e-9*discount*forward; // includes the grid solver tolerance
        QL_ENSURE(price >= lower-tol && price <= upper+tol,
                  "price outside vanilla bounds; check the grid or increase integration order");
        return std::clamp<Real>(price, lower, upper);
    }

    TwoFactorHestonSmileEngine::TwoFactorHestonSmileEngine(
        Handle<Quote> spot, Handle<YieldTermStructure> riskFree,
        Handle<YieldTermStructure> dividends, TwoFactorHestonSmile smile,
        std::vector<VarianceEvent> events)
    : spot_(std::move(spot)), riskFree_(std::move(riskFree)), dividends_(std::move(dividends)),
      smile_(std::move(smile)), events_(std::move(events)) {
        for (const auto& e : events_)
            QL_REQUIRE(e.date != Date() && std::isfinite(e.variance) && e.variance >= 0.0 &&
                       e.jumpShare >= 0.0 && e.jumpShare <= 1.0 &&
                       (e.windowDays > 0 || e.jumpShare == 1.0), "invalid scheduled event");
        registerWith(spot_);
        registerWith(riskFree_);
        registerWith(dividends_);
    }

    void TwoFactorHestonSmileEngine::calculate() const {
        QL_REQUIRE(arguments_.exercise->type() == Exercise::European, "European exercise required");
        const auto payoff = ext::dynamic_pointer_cast<PlainVanillaPayoff>(arguments_.payoff);
        QL_REQUIRE(payoff, "plain-vanilla payoff required");
        QL_REQUIRE(!spot_.empty() && !riskFree_.empty() && !dividends_.empty(),
                   "missing spot or yield curve");
        const Date today = riskFree_->referenceDate(), expiry = arguments_.exercise->lastDate();
        QL_REQUIRE(dividends_->referenceDate() == today, "yield curve reference dates must agree");
        const Time t = riskFree_->timeFromReference(expiry);
        const DiscountFactor discount = riskFree_->discount(expiry);
        const Real forward = spot_->value()*dividends_->discount(expiry)/discount;
        Real eventVariance = 0.0;
        for (const auto& e : events_) {
            if (e.date <= today)
                continue;
            if (e.windowDays > 0 && e.jumpShare < 1.0) {
                const Date from = std::max(today, e.date-static_cast<Integer>(e.windowDays));
                const Date to = std::min(expiry, e.date);
                if (to > from)
                    eventVariance += e.variance*(1.0-e.jumpShare)*daysBetween(from,to)/e.windowDays;
            }
            if (e.date <= expiry)
                eventVariance += e.variance*e.jumpShare;
        }
        results_.value = smile_.price(payoff->optionType(), forward, payoff->strike(), t,
                                      discount, eventVariance);
    }

}
