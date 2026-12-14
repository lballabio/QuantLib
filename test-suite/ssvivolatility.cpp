/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Shreehitha Arushan Cheekoti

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

#include "toplevelfixture.hpp"
#include "utilities.hpp"
#include <ql/experimental/volatility/ssviblackvolsurface.hpp>
#include <ql/experimental/volatility/svismilesection.hpp>
#include <ql/math/functional.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancecurve.hpp>
#include <ql/termstructures/volatility/equityfx/localvolsurface.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(SsviVolatilityTests)

namespace {

    struct CommonVars {
        Date today;
        DayCounter dc;
        ext::shared_ptr<SimpleQuote> spot;
        Handle<YieldTermStructure> rTS, qTS;
        Handle<BlackVolTermStructure> atmVol;

        CommonVars() {
            today = Date(26, November, 2026);
            Settings::instance().evaluationDate() = today;
            dc = Actual365Fixed();
            spot = ext::make_shared<SimpleQuote>(100.0);
            rTS = Handle<YieldTermStructure>(flatRate(today, 0.03, dc));
            qTS = Handle<YieldTermStructure>(flatRate(today, 0.01, dc));

            std::vector<Date> dates = {today + 1 * Months, today + 3 * Months,
                                       today + 6 * Months, today + 1 * Years,
                                       today + 2 * Years,  today + 5 * Years};
            std::vector<Volatility> vols = {0.25, 0.22, 0.21, 0.20, 0.20, 0.19};
            atmVol = Handle<BlackVolTermStructure>(
                ext::make_shared<BlackVarianceCurve>(today, dates, vols, dc));
        }

        ext::shared_ptr<SsviBlackVolSurface>
        surface(Real rho, const ext::shared_ptr<SsviPhi>& phi) const {
            return ext::make_shared<SsviBlackVolSurface>(Handle<Quote>(spot), qTS, rTS,
                                                         atmVol, rho, phi);
        }
    };

    std::vector<ext::shared_ptr<SsviPhi>> curvatures() {
        return {ext::make_shared<SsviPowerLawPhi>(1.2, 0.4),
                // on the no-arbitrage boundary for |rho| = 0.6
                ext::make_shared<SsviPowerLawPhi>(1.25, 0.5),
                ext::make_shared<SsviHestonLikePhi>(0.6),
                ext::make_shared<SsviHestonLikePhi>(0.4)};
    }

    const Real rhos[] = {-0.6, -0.3, 0.0, 0.4};
    const Time times[] = {0.02, 0.1, 0.25, 0.5, 1.0, 2.0, 3.0, 5.0, 8.0};
    const Real logMoneyness[] = {-2.0, -1.0, -0.5, -0.2, -0.05, 0.0,
                                 0.05, 0.2,  0.5,  1.0,  1.5};
}


BOOST_AUTO_TEST_CASE(testSlicesMatchSviSmileSection) {
    BOOST_TEST_MESSAGE("Testing SSVI slices against SVI smile sections...");

    CommonVars vars;
    const Real tolerance = 1.0e-12;

    for (const auto& phi : curvatures()) {
        for (Real rho : rhos) {
            auto surface = vars.surface(rho, phi);
            for (Time t : times) {
                const Real forward = surface->forward(t);
                const Real theta = surface->theta(t);

                QL_CHECK_CLOSE(forward,
                               vars.spot->value() * vars.qTS->discount(t) / vars.rTS->discount(t),
                               tolerance);
                // ATM total variance
                QL_CHECK_CLOSE(surface->blackVariance(t, forward, true), theta, tolerance);

                SviSmileSection svi(t, forward, surface->sviParameters(t));
                auto smile = surface->smileSection(t, true);

                for (Real k : logMoneyness) {
                    const Real strike = forward * std::exp(k);
                    const Real ssviVariance = surface->blackVariance(t, strike, true);
                    const Real phiTheta = (*phi)(theta);
                    const Real expected =
                        0.5 * theta *
                        (1.0 + rho * phiTheta * k +
                         std::sqrt(squared(phiTheta * k + rho) + 1.0 - rho * rho));

                    if (std::fabs(ssviVariance - expected) > tolerance ||
                        std::fabs(svi.variance(strike) - ssviVariance) > tolerance ||
                        std::fabs(smile->variance(strike) - ssviVariance) > tolerance)
                        BOOST_ERROR("SSVI slice mismatch"
                                    << "\n    t:                " << t
                                    << "\n    rho:              " << rho
                                    << "\n    strike:           " << strike
                                    << "\n    SSVI variance:    " << ssviVariance
                                    << "\n    closed form:      " << expected
                                    << "\n    SviSmileSection:  " << svi.variance(strike)
                                    << "\n    smileSection():   " << smile->variance(strike));
                }
            }
        }
    }
}


BOOST_AUTO_TEST_CASE(testNoStaticArbitrage) {
    BOOST_TEST_MESSAGE("Testing absence of static arbitrage in SSVI surfaces...");

    CommonVars vars;
    const Real h = 1.0e-4;

    for (const auto& phi : curvatures()) {
        for (Real rho : rhos) {
            auto surface = vars.surface(rho, phi);

            auto w = [&](Real k, Time t) {
                return surface->blackVariance(t, surface->forward(t) * std::exp(k), true);
            };

            // butterfly arbitrage: Durrleman's condition g(k) >= 0
            for (Time t : times) {
                for (Real k = -3.0; k <= 3.0; k += 0.05) {
                    const Real w0 = w(k, t);
                    const Real w1 = (w(k + h, t) - w(k - h, t)) / (2.0 * h);
                    const Real w2 = (w(k + h, t) - 2.0 * w0 + w(k - h, t)) / (h * h);
                    const Real g = squared(1.0 - k * w1 / (2.0 * w0)) -
                                   0.25 * w1 * w1 * (1.0 / w0 + 0.25) + 0.5 * w2;
                    if (g < -1.0e-6)
                        BOOST_ERROR("butterfly arbitrage detected"
                                    << "\n    t:   " << t << "\n    k:   " << k
                                    << "\n    rho: " << rho << "\n    g:   " << g);
                }
            }

            // calendar-spread arbitrage: w(k, t) non-decreasing in t
            for (Real k = -3.0; k <= 3.0; k += 0.05) {
                Real previous = 0.0;
                for (Time t = 0.01; t <= 8.0; t += 0.01) {
                    const Real current = w(k, t);
                    if (current < previous - 1.0e-14)
                        BOOST_ERROR("calendar-spread arbitrage detected"
                                    << "\n    t:              " << t << "\n    k:              "
                                    << k << "\n    rho:            " << rho
                                    << "\n    w(k, t):        " << current
                                    << "\n    w(k, t - 0.01): " << previous);
                    previous = current;
                }
            }
        }
    }
}


BOOST_AUTO_TEST_CASE(testArbitrageableParametersAreRejected) {
    BOOST_TEST_MESSAGE("Testing rejection of SSVI parameters allowing arbitrage...");

    CommonVars vars;

    // invalid curvature parameters
    BOOST_CHECK_THROW(SsviPowerLawPhi(-0.5, 0.4), Error);
    BOOST_CHECK_THROW(SsviPowerLawPhi(1.0, 0.0), Error);
    BOOST_CHECK_THROW(SsviPowerLawPhi(1.0, 0.6), Error);
    BOOST_CHECK_THROW(SsviHestonLikePhi(0.0), Error);

    // invalid correlation
    auto phi = ext::make_shared<SsviPowerLawPhi>(1.0, 0.4);
    BOOST_CHECK_THROW(vars.surface(1.0, phi), Error);
    BOOST_CHECK_THROW(vars.surface(-1.2, phi), Error);

    // null curvature
    BOOST_CHECK_THROW(vars.surface(0.0, ext::shared_ptr<SsviPhi>()), Error);

    // power law: eta (1 + |rho|) <= 2
    BOOST_CHECK_NO_THROW(vars.surface(-0.6, ext::make_shared<SsviPowerLawPhi>(1.25, 0.5)));
    BOOST_CHECK_THROW(vars.surface(-0.6, ext::make_shared<SsviPowerLawPhi>(1.3, 0.5)), Error);
    BOOST_CHECK_THROW(vars.surface(0.5, ext::make_shared<SsviPowerLawPhi>(1.5, 0.3)), Error);

    // Heston-like: lambda >= (1 + |rho|) / 4
    BOOST_CHECK_NO_THROW(vars.surface(0.6, ext::make_shared<SsviHestonLikePhi>(0.4)));
    BOOST_CHECK_THROW(vars.surface(0.6, ext::make_shared<SsviHestonLikePhi>(0.39)), Error);
    BOOST_CHECK_THROW(vars.surface(-0.2, ext::make_shared<SsviHestonLikePhi>(0.25)), Error);
}


BOOST_AUTO_TEST_CASE(testLocalVolatility) {
    BOOST_TEST_MESSAGE("Testing local volatility implied by SSVI surfaces...");

    CommonVars vars;

    for (const auto& phi : curvatures()) {
        for (Real rho : rhos) {
            Handle<BlackVolTermStructure> surface(vars.surface(rho, phi));
            LocalVolSurface localVol(surface, vars.rTS, vars.qTS, Handle<Quote>(vars.spot));

            for (Time t : {0.05, 0.25, 0.5, 1.0, 2.0, 4.0}) {
                for (Real s = 40.0; s <= 250.0; s += 5.0) {
                    const Volatility sigma = localVol.localVol(t, s, true);
                    if (!(sigma > 0.0) || !std::isfinite(sigma))
                        BOOST_ERROR("invalid local volatility"
                                    << "\n    t:         " << t << "\n    underlying: " << s
                                    << "\n    rho:        " << rho
                                    << "\n    local vol:  " << sigma);
                }
            }
        }
    }
}


BOOST_AUTO_TEST_CASE(testObservability) {
    BOOST_TEST_MESSAGE("Testing observability of SSVI surfaces...");

    CommonVars vars;
    auto atmQuote = ext::make_shared<SimpleQuote>(0.20);
    Handle<BlackVolTermStructure> atmVol(ext::make_shared<BlackConstantVol>(
        vars.today, NullCalendar(), Handle<Quote>(atmQuote), vars.dc));

    auto surface = ext::make_shared<SsviBlackVolSurface>(
        Handle<Quote>(vars.spot), vars.qTS, vars.rTS, atmVol, -0.4,
        ext::make_shared<SsviPowerLawPhi>(1.0, 0.4));

    Flag flag;
    flag.registerWith(surface);

    const Time t = 1.0;
    const Real strike = 90.0;

    // ATM volatility
    Real before = surface->blackVariance(t, strike);
    atmQuote->setValue(0.25);
    if (!flag.isUp())
        BOOST_ERROR("observer was not notified of ATM volatility change");
    QL_CHECK_CLOSE(surface->theta(t), 0.25 * 0.25 * t, 1.0e-12);
    if (surface->blackVariance(t, strike) <= before)
        BOOST_ERROR("ATM volatility change was not propagated");

    // spot: changes the forward, hence the log-moneyness of a fixed strike
    flag.lower();
    before = surface->blackVariance(t, strike);
    vars.spot->setValue(110.0);
    if (!flag.isUp())
        BOOST_ERROR("observer was not notified of spot change");
    QL_CHECK_CLOSE(surface->forward(t),
                   110.0 * vars.qTS->discount(t) / vars.rTS->discount(t), 1.0e-12);
    if (std::fabs(surface->blackVariance(t, strike) - before) < 1.0e-8)
        BOOST_ERROR("spot change was not propagated");
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
