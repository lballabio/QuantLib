/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2025 Raghav Subbarao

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

/*! \file fxlocalvol.cpp
    \brief Tests for the FX local vol surface and FxVanillaBumpRisk Greek calculator.
*/

#include "fxtestmarkets.hpp"
#include "toplevelfixture.hpp"
#include "utilities.hpp"

#include <ql/experimental/fxslv/conventions/fxsettlementconvention.hpp>
#include <ql/experimental/fxslv/conventions/fxtenorexpiry.hpp>
#include <ql/experimental/fxslv/fxlocalvolsurface.hpp>
#include <ql/experimental/fxslv/fxmarketchange.hpp>
#include <ql/experimental/fxslv/fxsettlementforeigncurve.hpp>
#include <ql/experimental/fxslv/fxvariancesurface.hpp>
#include <ql/experimental/fxslv/fxpnlexplain.hpp>
#include <ql/experimental/fxslv/fxpositionpricer.hpp>
#include <ql/experimental/fxslv/fxriskengine.hpp>
#include <ql/experimental/fxslv/smilesections/fxsmilesectionbystrike.hpp>
#include <ql/termstructures/volatility/equityfx/localvolsurface.hpp>
#include <ql/termstructures/volatility/equityfx/noexceptlocalvolsurface.hpp>
#include <ql/experimental/fxslv/tradingtime/tradingtimetermstructure.hpp>
#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/experimental/fxslv/tradingtime/tradingtimedaycounter.hpp>
#include <ql/experimental/fxslv/tradingtime/tradingtimeyieldtermstructure.hpp>
#include <ql/pricingengines/vanilla/analyticeuropeanengine.hpp>
#include <ql/experimental/fxslv/fxvanillagreeks.hpp>
#include <ql/experimental/fxslv/fxfdvanillaengine.hpp>
#include <ql/processes/blackscholesprocess.hpp>
#include <ql/instruments/vanillaoption.hpp>
#include <ql/exercise.hpp>
#include <ql/instruments/payoffs.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/pricingengines/blackdeltacalculator.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/instruments/makeois.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/termstructures/yield/flatforward.hpp>
#include <ql/quotes/deltavolquote.hpp>
#include <ql/experimental/fxslv/fxslvpricingcontext.hpp>
#include <ql/experimental/fxslv/stochvolcalibrator.hpp>
#include <ql/experimental/fxslv/slvleveragecalibrator.hpp>
#include <ql/time/daycounters/actual360.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <ql/time/calendars/weekendsonly.hpp>
#include <ql/time/calendars/nullcalendar.hpp>
#include <ql/time/calendars/target.hpp>
#include <ql/settings.hpp>
#include <ql/termstructures/volatility/equityfx/blackconstantvol.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancecurve.hpp>
#include <ql/termstructures/volatility/equityfx/blackvariancesurface.hpp>
#include <map>
#include <sstream>
#include <cmath>

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(FxLocalVolTests)

// ─────────────────────────────────────────────────────────────────────────────
//  Shared market data used by all tests.
// ─────────────────────────────────────────────────────────────────────────────

namespace {

    // Smile sections for the local-vol and SLV tests.  Quadratic smiles are
    // a convenient approximation but fail in practice, notably in the wings
    // that Dupire and SLV depend on, so these tests use SABR (SVI also works).
    using TestSmileSection = FxSabrSmileSection;
    const FxSmileModel testSmileModel = FxSmileModel::Sabr;  // the same, for surfaces

    // The quotes of a test market: 3M and 6M pillars, 25 and 10 delta
    struct FxMarketQuotes {
        struct Vol { Real atm, rr25, bf25, rr10, bf10; };
        std::string foreign, domestic;
        Real spot, foreignRate, domesticRate;
        DeltaVolQuote::DeltaType deltaType;
        DeltaVolQuote::AtmType atmType;
        std::vector<Vol> vols;

        // EUR/USD: forward deltas, no premium adjustment
        static FxMarketQuotes eurusd() {
            return {"EUR", "USD", 1.0850, 0.04, 0.0525, DeltaVolQuote::Fwd, DeltaVolQuote::AtmFwd,
                    {{0.0850, -0.014, 0.0045, -0.0280, 0.0095},     // 3M
                     {0.0900, -0.016, 0.0050, -0.0310, 0.0105}}};   // 6M
        }
        // USD/JPY: premium in USD, the foreign currency, so premium-adjusted
        // spot deltas and a delta-neutral ATM, as quoted up to 1Y
        static FxMarketQuotes usdjpy() {
            return {"USD", "JPY", 150.0, 0.0525, 0.001, DeltaVolQuote::PaSpot,
                    DeltaVolQuote::AtmDeltaNeutral,
                    {{0.1000, -0.015, 0.0035, -0.0280, 0.0120},     // 3M
                     {0.1050, -0.018, 0.0040, -0.0330, 0.0135}}};   // 6M
        }
    };

    struct FxMarket {
        Date today;
        Date expiry3M;
        Date expiry6M;

        DayCounter dc;
        Handle<YieldTermStructure> foreignTs; // foreign
        Handle<YieldTermStructure> domesticTs; // domestic
        Handle<TradingTimeTermStructure> timeTs;

        ext::shared_ptr<SimpleQuote> spotSQ;
        Handle<Quote> spot;

        std::vector<Date> pillars;
        std::vector<Handle<Quote>> atms;
        std::vector<std::vector<Handle<Quote>>> rrs, bfs;
        std::vector<Real> deltas;
        std::vector<ext::shared_ptr<SimpleQuote>> atmSQs;

        // Per-pillar RR and BF SimpleQuotes for rega/sega.
        std::vector<std::vector<ext::shared_ptr<SimpleQuote>>> rrPillarSQs, bfPillarSQs;
        std::vector<Time> rrPillarTimes, bfPillarTimes;

        DeltaVolQuote::DeltaType deltaType;
        DeltaVolQuote::AtmType   atmType;
        FxRrBfQuotes::FlyType  flyType;

        FxSettleConvention settlement{WeekendsOnly(), 2};
        Real holidayWeight;
        std::string foreignCcy, domesticCcy;

        ext::shared_ptr<FxVarianceSurface> surface;
        // the local-vol process on the surface, from makeFxLocalVolProcess
        // with the curves on the surface's trading-time clock
        ext::shared_ptr<GeneralizedBlackScholesProcess> process;
        // the local-vol process of the pair's market, for pricing
        ext::shared_ptr<GeneralizedBlackScholesProcess> tradingTimeProcess;

        explicit FxMarket(Real holidayWeight = 0.2,
                          std::vector<ext::shared_ptr<TradingTimeEvent>> events = {})
        : FxMarket(FxMarketQuotes::eurusd(), holidayWeight, std::move(events)) {}

        explicit FxMarket(const FxMarketQuotes& quotes,
                          Real holidayWeight = 0.2,
                          std::vector<ext::shared_ptr<TradingTimeEvent>> events = {})
        : holidayWeight(holidayWeight), foreignCcy(quotes.foreign), domesticCcy(quotes.domestic) {
            today    = Date(2, January, 2024);
            expiry3M = Date(2, April,   2024);
            expiry6M = Date(2, July,    2024);
            Settings::instance().evaluationDate() = today;
            dc = Actual365Fixed();

            foreignTs = Handle<YieldTermStructure>(
                ext::make_shared<FlatForward>(0, NullCalendar(), quotes.foreignRate, dc));
            domesticTs = Handle<YieldTermStructure>(
                ext::make_shared<FlatForward>(0, NullCalendar(), quotes.domesticRate, dc));
            timeTs = Handle<TradingTimeTermStructure>(ext::make_shared<TradingTimeTermStructure>(
                today, WeekendsOnly(), holidayWeight, std::move(events)));

            spotSQ = ext::make_shared<SimpleQuote>(quotes.spot);
            spot   = Handle<Quote>(spotSQ);

            deltaType = quotes.deltaType;
            atmType   = quotes.atmType;
            flyType   = FxRrBfQuotes::SmileStrangle;
            deltas    = { 0.25, 0.10 };

            // Two pillars: 3M and 6M
            pillars = { expiry3M, expiry6M };

            const std::vector<FxMarketQuotes::Vol>& mkt = quotes.vols;
            QL_REQUIRE(mkt.size() == pillars.size(), "one set of vols per pillar needed");

            rrPillarSQs.resize(pillars.size());
            bfPillarSQs.resize(pillars.size());
            rrPillarTimes.resize(pillars.size());
            bfPillarTimes.resize(pillars.size());

            for (Size i = 0; i < pillars.size(); ++i) {
                auto atmSQ  = ext::make_shared<SimpleQuote>(mkt[i].atm);
                auto rr25SQ = ext::make_shared<SimpleQuote>(mkt[i].rr25);
                auto rr10SQ = ext::make_shared<SimpleQuote>(mkt[i].rr10);
                auto bf25SQ = ext::make_shared<SimpleQuote>(mkt[i].bf25);
                auto bf10SQ = ext::make_shared<SimpleQuote>(mkt[i].bf10);

                atmSQs.push_back(atmSQ);
                rrPillarSQs[i] = { rr25SQ, rr10SQ };
                bfPillarSQs[i] = { bf25SQ, bf10SQ };

                const Time T = dc.yearFraction(today, pillars[i]);
                rrPillarTimes[i] = bfPillarTimes[i] = T;

                atms.push_back(Handle<Quote>(atmSQ));
                rrs.push_back({ Handle<Quote>(rr25SQ), Handle<Quote>(rr10SQ) });
                bfs.push_back({ Handle<Quote>(bf25SQ), Handle<Quote>(bf10SQ) });
            }

            surface = ext::make_shared<FxVarianceSurface>(testSmileModel, FxVolInterpolation::Ncp,
                today, spot, pillars, atms, rrs, bfs, deltas,
                foreignTs, domesticTs, timeTs,
                pairConventions(),
                WeekendsOnly(), Following, true);
            surface->enableExtrapolation();

            process = makeFxLocalVolProcess(
                spot,
                Handle<YieldTermStructure>(
                    ext::make_shared<TradingTimeYieldTermStructure>(foreignTs, timeTs)),
                Handle<YieldTermStructure>(
                    ext::make_shared<TradingTimeYieldTermStructure>(domesticTs, timeTs)),
                settlement, Handle<BlackVolTermStructure>(surface));
            tradingTimeProcess = pairMarket().localVolProcess();
        }

        // The pair's conventions
        FxPairConventions pairConventions() const {
            return FxPairConventions(foreignCcy, domesticCcy, settlement, FxExpiryCut(10),
                                     deltaType, atmType, flyType);
        }

        // The pair's market, from the quotes' current values (without the
        // trading-time events the surface may have been given)
        FxPairMarket pairMarket(FxSmileModel model = FxSmileModel::Sabr) const {
            // the 3M and 6M tenors, whose expiries are the pillars
            FxVolQuotes quotes;
            quotes.tenors = {3 * Months, 6 * Months};
            quotes.deltas = deltas;
            for (Size i = 0; i < pillars.size(); ++i) {
                quotes.atms.push_back(atms[i]->value());
                quotes.riskReversals.push_back({rrs[i][0]->value(), rrs[i][1]->value()});
                quotes.butterflies.push_back({bfs[i][0]->value(), bfs[i][1]->value()});
            }
            return FxPairMarket(today, pairConventions(), spot->value(), foreignTs, domesticTs,
                                quotes, {},
                                FxVolSurfaceConfig(model, FxVolInterpolation::Ncp,
                                                   holidayWeight));
        }

        // Build a 3M EUR call at ATM forward
        ext::shared_ptr<VanillaOption> makeAtmCall() const {
            Time T   = dc.yearFraction(today, expiry3M);
            Real fwd = spot->value() * foreignTs->discount(T) / domesticTs->discount(T);
            auto payoff   = ext::make_shared<PlainVanillaPayoff>(Option::Call, fwd);
            auto exercise = ext::make_shared<EuropeanExercise>(expiry3M);
            return ext::make_shared<VanillaOption>(payoff, exercise);
        }

        // Build a 3M EUR put at ATM forward
        ext::shared_ptr<VanillaOption> makeAtmPut() const {
            Time T   = dc.yearFraction(today, expiry3M);
            Real fwd = spot->value() * foreignTs->discount(T) / domesticTs->discount(T);
            auto payoff   = ext::make_shared<PlainVanillaPayoff>(Option::Put, fwd);
            auto exercise = ext::make_shared<EuropeanExercise>(expiry3M);
            return ext::make_shared<VanillaOption>(payoff, exercise);
        }
    };

} // anonymous namespace


// ─────────────────────────────────────────────────────────────────────────────
//  Test 1: Local vol surface values are non-negative
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testLocalVolSurfaceNonNegative) {
    BOOST_TEST_MESSAGE("Testing FX local vol surface: values are non-negative...");

    FxMarket mkt;

    FxLocalVolSurface lv(mkt.tradingTimeProcess->blackVolatility(),
                         mkt.tradingTimeProcess->riskFreeRate(),
                         mkt.tradingTimeProcess->dividendYield(),
                         mkt.tradingTimeProcess->stateVariable());
    lv.enableExtrapolation();

    std::vector<Time> times  = { 1.0/12, 3.0/12, 6.0/12 };
    std::vector<Real> strikes = { 0.95, 1.00, 1.05, 1.08, 1.10, 1.15 };

    for (Time t : times)
        for (Real K : strikes) {
            Volatility vol = lv.localVol(t, K, true);
            BOOST_CHECK_MESSAGE(
                vol > 0.0,
                "negative local vol " << vol
                << " at T=" << t << ", K=" << K);
        }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Test 2: FixedLocalVolSurface agrees with Dupire at grid points
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testFixedLocalVolConsistency) {
    BOOST_TEST_MESSAGE("Testing FX local vol: FixedLocalVolSurface agrees with "
                       "Dupire at sample points...");

    FxMarket mkt;
    auto option = mkt.makeAtmCall();

    FxVanillaBumpRisk riskCalc(option, mkt.pairMarket());

    std::vector<Time> times   = { 1.0/12, 3.0/12, 6.0/12 };
    std::vector<Real> strikes = { 0.95, 1.00, 1.05, 1.10 };

    auto fixedLV = riskCalc.buildFixedLocalVolSurface(times, strikes);
    fixedLV->enableExtrapolation();

    FxLocalVolSurface lvDupire(mkt.tradingTimeProcess->blackVolatility(),
                               mkt.tradingTimeProcess->riskFreeRate(),
                               mkt.tradingTimeProcess->dividendYield(),
                               mkt.tradingTimeProcess->stateVariable());
    lvDupire.enableExtrapolation();

    const Real tol = 1e-10;
    for (Time t : times)
        for (Real K : strikes) {
            Real lvD = lvDupire.localVol(t, K, true);
            Real lvF = fixedLV->localVol(t, K, true);
            BOOST_CHECK_MESSAGE(
                std::fabs(lvD - lvF) < tol,
                "Dupire=" << lvD << " FixedLV=" << lvF
                << " diff=" << std::fabs(lvD - lvF)
                << " at T=" << t << " K=" << K);
        }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Test 3: Greek signs
//    Call:  spotDelta > 0, spotGamma > 0, theta < 0, volga > 0, vega > 0
//    Put:   spotDelta < 0, spotGamma > 0, theta < 0, volga > 0, vega > 0
//    navva = 0.01 S vanna (by construction)
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testGreekSigns) {
    BOOST_TEST_MESSAGE("Testing FX local vol Greeks: sign conventions...");

    FxMarket mkt;

    // ── Call Greeks ──────────────────────────────────────────────────────────
    {
        auto option = mkt.makeAtmCall();
        FxVanillaBumpRisk riskCalc(option, mkt.pairMarket(),
                                   /*notional=*/1.0e6,
                                   /*spotBump=*/0.001,
                                   /*volBump=*/0.01,
                                   /*rrBump=*/0.001,
                                   /*bfBump=*/0.001,
                                   /*tGrid=*/50, /*xGrid=*/50);

        FxVanillaGreeks g = riskCalc.calculate();

        BOOST_CHECK_MESSAGE(g.npv       > 0.0, "call NPV must be positive: "    << g.npv);
        BOOST_CHECK_MESSAGE(g.spotDelta > 0.0, "call spot delta must be >0: "   << g.spotDelta);
        BOOST_CHECK_MESSAGE(g.fwdDelta  > 0.0, "call fwd delta must be >0: "    << g.fwdDelta);
        BOOST_CHECK_MESSAGE(g.spotGamma > 0.0, "call spot gamma must be >0: "   << g.spotGamma);
        BOOST_CHECK_MESSAGE(g.fwdGamma  > 0.0, "call fwd gamma must be >0: "    << g.fwdGamma);
        BOOST_CHECK_MESSAGE(g.theta     < 0.0, "call theta must be negative: "  << g.theta);
        BOOST_CHECK_MESSAGE(g.vega      > 0.0, "call vega must be positive: "   << g.vega);
        // at the money forward d1 d2 = -sigma^2 T / 4: volga is about 0, slightly negative
        BOOST_CHECK_MESSAGE(std::fabs(g.volga) < 1.0e-3 * g.vega,
                            "call volga at the money should be about 0: " << g.volga);

        // navva is vanna in other units: the change of vega (USD) per 1% spot
        // move against that of delta (EUR) per 1% vol move
        BOOST_CHECK_CLOSE(g.navva, 0.01 * mkt.spot->value() * g.vanna, 1.0e-10);
    }

    // ── Put Greeks ───────────────────────────────────────────────────────────
    {
        auto option = mkt.makeAtmPut();
        FxVanillaBumpRisk riskCalc(option, mkt.pairMarket(),
                                   /*notional=*/1.0e6,
                                   /*spotBump=*/0.001,
                                   /*volBump=*/0.01,
                                   /*rrBump=*/0.001,
                                   /*bfBump=*/0.001,
                                   /*tGrid=*/50, /*xGrid=*/50);

        FxVanillaGreeks g = riskCalc.calculate();

        BOOST_CHECK_MESSAGE(g.npv       > 0.0, "put NPV must be positive: "    << g.npv);
        BOOST_CHECK_MESSAGE(g.spotDelta < 0.0, "put spot delta must be <0: "   << g.spotDelta);
        BOOST_CHECK_MESSAGE(g.fwdDelta  < 0.0, "put fwd delta must be <0: "    << g.fwdDelta);
        BOOST_CHECK_MESSAGE(g.spotGamma > 0.0, "put spot gamma must be >0: "   << g.spotGamma);
        BOOST_CHECK_MESSAGE(g.fwdGamma  > 0.0, "put fwd gamma must be >0: "    << g.fwdGamma);
        BOOST_CHECK_MESSAGE(g.theta     < 0.0, "put theta must be negative: "  << g.theta);
        BOOST_CHECK_MESSAGE(g.vega      > 0.0, "put vega must be positive: "   << g.vega);
        // at the money forward d1 d2 = -sigma^2 T / 4: volga is about 0, slightly negative
        BOOST_CHECK_MESSAGE(std::fabs(g.volga) < 1.0e-3 * g.vega,
                            "put volga at the money should be about 0: " << g.volga);
    }

    // ── Out of the money, d1 and d2 have the same sign and volga is positive ─
    for (Real moneyness : {0.95, 1.05}) {
        const Option::Type type = moneyness > 1.0 ? Option::Call : Option::Put;
        const Real strike = moneyness * mkt.surface->fwd(mkt.expiry3M);
        auto option = ext::make_shared<VanillaOption>(
            ext::make_shared<PlainVanillaPayoff>(type, strike),
            ext::make_shared<EuropeanExercise>(mkt.expiry3M));
        FxVanillaBumpRisk riskCalc(option, mkt.pairMarket(), 1.0e6, 0.001, 0.01, 0.001, 0.001,
                                   50, 50);
        for (FxGreekModel::Type model : {FxGreekModel::StickyStrike, FxGreekModel::StickyDelta,
                                   FxGreekModel::FrozenLocalVol}) {
            const FxVanillaGreeks g = riskCalc.calculate(model);
            BOOST_CHECK_MESSAGE(g.volga > 0.0, model << ": " << (type == Option::Call ? "call" : "put")
                                                     << " volga at " << moneyness
                                                     << " F must be positive: " << g.volga);
            BOOST_CHECK_MESSAGE(g.spotGamma > 0.0, model << ": "
                                                         << (type == Option::Call ? "call" : "put")
                                                         << " gamma at " << moneyness
                                                         << " F must be positive: " << g.spotGamma);
        }
    }
}

BOOST_AUTO_TEST_CASE(testThetaIsTheRollOfTheMarket) {
    BOOST_TEST_MESSAGE("Testing that FX vanilla theta is the P&L of the roll of the market...");

    FxMarket mkt;
    auto option = mkt.makeAtmCall();
    const Real notional = 1.0e6;
    FxVanillaBumpRisk riskCalc(option, mkt.pairMarket(), notional);
    // the Black theta is the P&L the explain reports from today's market to
    // the rolled one, i.e. with no market move
    const Date next = mkt.settlement.calendar().advance(mkt.today, 1, Days);
    const Real theta = riskCalc.calculate().theta;
    const auto strike = ext::dynamic_pointer_cast<StrikedTypePayoff>(option->payoff())->strike();
    const FxPairMarket today = riskCalc.market();
    const FxPnlExplainResult r = fxVanillaPnlExplain(Option::Call, strike, mkt.expiry3M, notional,
                                                     today, today.rolled(next));
    BOOST_CHECK_LT(theta, 0.0);
    BOOST_CHECK_CLOSE(theta, r.total, 1.0e-4);
    // ...which the explain splits into the theta at today's vol and the vol roll
    BOOST_CHECK_CLOSE(theta, r.theta + r.volRollAtm + r.volRollRiskReversal + r.volRollButterfly +
                                 r.volRollOther, 1.0);
    // the evaluation date is today's again
    BOOST_CHECK_EQUAL(Settings::instance().evaluationDate(), mkt.today);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Test 4: Put-call parity
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testPutCallParity) {
    BOOST_TEST_MESSAGE("Testing FX local vol: put-call parity...");

    FxMarket mkt;
    const Real notional = 1.0e6;

    auto callOption = mkt.makeAtmCall();
    auto putOption  = mkt.makeAtmPut();

    FxVanillaBumpRisk callCalc(callOption, mkt.pairMarket(),
                                notional, 0.001, 0.001, 0.001, 0.001, 200, 200);
    FxVanillaBumpRisk putCalc(putOption, mkt.pairMarket(),
                               notional, 0.001, 0.001, 0.001, 0.001, 200, 200);

    // the spot greeks of frozen local vol, read from the finite-difference
    // solution; the value and vega are the smile's
    FxVanillaGreeks callG = callCalc.calculate(FxGreekModel::FrozenLocalVol);
    FxVanillaGreeks putG  = putCalc.calculate(FxGreekModel::FrozenLocalVol);

    // For ATM forward: call NPV - put NPV ≈ 0
    const Real priceTol = 10.0; // $10 on a 1M notional position
    BOOST_CHECK_MESSAGE(
        std::fabs(callG.npv - putG.npv) < priceTol,
        "put-call parity violation: call-put=" << (callG.npv - putG.npv)
        << " (tolerance=" << priceTol << ")");

    // Gamma, vanna and vega parity: C - P is linear in the forward, so the
    // call's and the put's gammas and vannas are equal in the model, and the
    // difference of their deltas is the sticky-strike one.  The solver meets
    // this to second order in the spot grid, thanks to its Dirichlet
    // boundaries: the gammas are 0.12% apart on 50 points, 0.028% on 100,
    // 0.007% on 200, 0.0017% on 400; the delta difference is off by 2,057,
    // 504, 125 and 31 on 990,077.  (With QuantLib's default boundaries the
    // local vol of the wings, 0.3 to 0.9, left the gammas 0.2-0.3% apart on
    // every grid.)  Vega is the smile's, and meets parity exactly.
    BOOST_CHECK_MESSAGE(
        std::fabs(callG.spotGamma - putG.spotGamma) < 2.0e-4 * callG.spotGamma,
        "gamma parity violation: call gamma=" << callG.spotGamma
        << " put gamma=" << putG.spotGamma);
    BOOST_CHECK_MESSAGE(
        std::fabs(callG.vanna - putG.vanna) < 2.0e-4 * std::fabs(callG.vanna),
        "vanna parity violation: call vanna=" << callG.vanna
        << " put vanna=" << putG.vanna);
    const Real stickyStrikeDeltaDiff =
        callCalc.calculate(FxGreekModel::StickyStrike).spotDelta -
        putCalc.calculate(FxGreekModel::StickyStrike).spotDelta;
    BOOST_CHECK_MESSAGE(
        std::fabs(callG.spotDelta - putG.spotDelta - stickyStrikeDeltaDiff) <
            4.0e-4 * stickyStrikeDeltaDiff,
        "delta parity violation: call-put delta=" << (callG.spotDelta - putG.spotDelta)
        << " sticky strike=" << stickyStrikeDeltaDiff);
    // the local-vol prices meet parity too: the engine's Dirichlet boundaries
    // make C - P converge at second order (5.65, 1.38, 0.34, 0.085 USD on 50,
    // 100, 200, 400 points), where FdBlackScholesVanillaEngine stays about
    // 8.6 USD off on every grid
    const auto lvEngine = ext::make_shared<FxFdBlackScholesVanillaEngine>(
        mkt.pairMarket().localVolProcess(), 200, 200);
    callOption->setPricingEngine(lvEngine);
    putOption->setPricingEngine(lvEngine);
    const Real lvParity = (callOption->NPV() - putOption->NPV()) * notional;
    BOOST_CHECK_MESSAGE(std::fabs(lvParity) < 1.0,
                        "local-vol put-call parity violation: call-put=" << lvParity);
    BOOST_CHECK_MESSAGE(
        std::fabs(callG.vega - putG.vega) < 2.0e-3 * callG.vega,
        "vega parity violation: call vega=" << callG.vega
        << " put vega=" << putG.vega);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Test 5: Delta and gamma consistency
//
//  Taylor approximation: ΔV ≈ spotDelta × ds + 0.5 × spotGamma / (0.01 S) × ds²
//  spotDelta being dV/dS and spotGamma its change per 1% spot move
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testDeltaGammaConsistency) {
    BOOST_TEST_MESSAGE("Testing FX local vol: delta-gamma consistency...");

    FxMarket mkt;
    auto option = mkt.makeAtmCall();

    const Real notional = 1.0;  // unit notional for this test

    FxVanillaBumpRisk riskCalc(option, mkt.pairMarket(),
                                notional, 0.001, 0.001, 0.001, 0.001, 50, 50);
    FxVanillaGreeks g = riskCalc.calculate();

    Real S0  = mkt.spotSQ->value();
    Real ds  = 0.0005; // 5 pips absolute
    Real V0  = g.npv;

    // the market at the shifted spot, its smile re-anchored there
    FxVanillaBumpRisk shiftedCalc(option, mkt.pairMarket().withSpot(S0 + ds), notional, 0.001,
                                  0.001, 0.001, 0.001, 50, 50);
    Real Vshifted = shiftedCalc.calculate().npv;

    Real actualPnL = Vshifted - V0;

    // spotDelta is dV/dS, an amount of EUR; spotGamma its change per 1% spot
    Real predictedPnL = g.spotDelta * ds + 0.5 * g.spotGamma / (0.01 * S0) * ds * ds;

    // Allow 5% relative error in the second-order Taylor approximation
    Real relErr = std::fabs(actualPnL - predictedPnL) / std::fabs(actualPnL);
    BOOST_CHECK_MESSAGE(
        relErr < 0.05,
        "delta-gamma Taylor approx error=" << relErr * 100 << "% "
        << "(actual=" << actualPnL << " predicted=" << predictedPnL << ")");
}

// ─────────────────────────────────────────────────────────────────────────────
//  Test 6: BS vs local vol pricing
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testBsVsLocalVolPricing) {
    BOOST_TEST_MESSAGE("Testing FX local vol: BS vs local vol pricing...");

    // the greeks value a European option on the smile; local vol, on the
    // same surface, reprices it up to the error of its finite differences
    FxMarket mkt;
    auto option = mkt.makeAtmCall();
    const Real notional = 1.0e6;
    const FxPairMarket market = mkt.pairMarket();
    const Real npv = FxVanillaBumpRisk(option, market, notional).calculate().npv;
    option->setPricingEngine(
        ext::make_shared<FxFdBlackScholesVanillaEngine>(market.localVolProcess(), 200, 200));
    const Real lvNpv = option->NPV() * notional;
    BOOST_TEST_MESSAGE("  Black " << npv << ", local vol " << lvNpv);
    // 0.008% apart on 200 points
    BOOST_CHECK_CLOSE(lvNpv, npv, 0.05);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Test 7: Sticky-delta and local-vol (frozen local vol) deltas, with skew
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testStickyDeltaVsLocalVolDelta) {
    BOOST_TEST_MESSAGE("Testing FX local vol: sticky-delta and local-vol deltas...");

    FxMarket mkt;
    auto option = mkt.makeAtmCall();
    const Real notional = 1.0e6;

    FxVanillaBumpRisk riskCalc(option, mkt.pairMarket(),
                                notional,
                                /*spotBump=*/0.001,
                                /*volBump=*/0.001,
                                /*rrBump=*/0.001,
                                /*bfBump=*/0.001,
                                /*tGrid=*/50, /*xGrid=*/50,
                                /*lvTimePts=*/15, /*lvStrikePts=*/30);

    FxVanillaGreeks sdG = riskCalc.calculate(FxGreekModel::StickyDelta);
    FxVanillaGreeks lvG = riskCalc.calculate(FxGreekModel::FrozenLocalVol);

    BOOST_CHECK_MESSAGE(sdG.spotDelta > 0.0,
        "sticky-delta call spot delta must be >0: " << sdG.spotDelta);
    BOOST_CHECK_MESSAGE(lvG.spotDelta > 0.0,
        "local-vol call spot delta must be >0: " << lvG.spotDelta);

    BOOST_CHECK_MESSAGE(sdG.npv > 0.0, "sticky-delta NPV must be >0: " << sdG.npv);
    BOOST_CHECK_MESSAGE(lvG.npv > 0.0, "local-vol NPV must be >0: " << lvG.npv);

    // the greeks at fixed spot are the smile's in every model
    BOOST_CHECK_EQUAL(lvG.npv, sdG.npv);
    BOOST_CHECK_EQUAL(lvG.vega, sdG.vega);
    BOOST_CHECK_EQUAL(lvG.volga, sdG.volga);
    BOOST_CHECK_EQUAL(lvG.theta, sdG.theta);
    BOOST_CHECK_EQUAL(lvG.rega, sdG.rega);
    BOOST_CHECK_EQUAL(lvG.sega, sdG.sega);

    // Deltas must differ due to skew (at least 0.01% relative difference).
    const Real minRelDiff = 1.0e-4;
    const Real relDiff = std::fabs(sdG.spotDelta - lvG.spotDelta)
                         / std::fabs(sdG.spotDelta);
    BOOST_CHECK_MESSAGE(
        relDiff > minRelDiff,
        "sticky-delta and local-vol deltas should differ with non-zero skew: "
        << "sd=" << sdG.spotDelta << " ss=" << lvG.spotDelta
        << " relDiff=" << relDiff * 100.0 << "%"
        << " (min expected=" << minRelDiff * 100.0 << "%)");

    // A call's delta is its Black delta plus vega times the move of its
    // implied vol with spot at a fixed strike, which is about -skew with sticky
    // delta and +skew under local vol (Hagan et al., 2002).  With EUR put skew
    // (implied vol falling in the strike), the local-vol delta is the lower,
    // by about twice vega times the skew, in the units of the deltas
    BOOST_CHECK_MESSAGE(
        lvG.spotDelta < sdG.spotDelta,
        "with EUR put skew, the local-vol delta should be < the sticky-delta one: "
        << "sd=" << sdG.spotDelta << " lv=" << lvG.spotDelta);
    const Real strike = ext::dynamic_pointer_cast<StrikedTypePayoff>(option->payoff())->strike();
    const Real h = 0.001;
    const Real skew = (mkt.surface->marketVol(mkt.expiry3M, strike + h) -
                       mkt.surface->marketVol(mkt.expiry3M, strike - h)) / (2.0 * h);
    const Real expectedGap = 2.0 * (sdG.vega / 0.01) * std::fabs(skew);
    // the rule is first order: here the gap is EUR 120,607 against its 96,799
    BOOST_CHECK_CLOSE(sdG.spotDelta - lvG.spotDelta, expectedGap, 30.0);

    // sticky strike, implied vols at fixed strikes not moving, is the Black
    // delta at the option's vol, and lies between: sticky delta is above it
    // by vega times the skew (EUR 49,694 against 48,400 here), local vol
    // below it by about as much, its rule being the cruder (70,913 against
    // 48,400)
    const FxVanillaGreeks ssG = riskCalc.calculate(FxGreekModel::StickyStrike);
    BOOST_CHECK_EQUAL(ssG.npv, sdG.npv);
    BOOST_CHECK_EQUAL(ssG.volga, sdG.volga);
    BOOST_CHECK_LT(lvG.spotDelta, ssG.spotDelta);
    BOOST_CHECK_CLOSE(sdG.spotDelta - ssG.spotDelta, expectedGap / 2.0, 10.0);

    // navva = 0.01 S vanna in both modes
    BOOST_CHECK_CLOSE(sdG.navva, 0.01 * mkt.spot->value() * sdG.vanna, 1.0e-10);
    BOOST_CHECK_CLOSE(lvG.navva, 0.01 * mkt.spot->value() * lvG.vanna, 1.0e-10);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Sticky-delta greeks of a European vanilla are the smile's
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testStickyDeltaGreeksAreTheSmiles) {
    BOOST_TEST_MESSAGE("Testing that sticky-delta vanilla greeks are the smile's...");

    // The quote conventions are invariant to scaling spot and strikes
    // together, so a vanilla's sticky-delta price C(S, K) is homogeneous of
    // degree one: S dC/dS = C - K dC/dK and S^2 d2C/dS2 = K^2 d2C/dK2, the
    // strike derivatives at fixed spot being those of Black on the smile.
    // Checked on forward deltas (EUR/USD) and premium-adjusted spot deltas
    // with a delta-neutral ATM (USD/JPY); the spot bump is small, since the
    // spot derivatives are differences over markets rebuilt at bumped spots
    // (to 1e-7 here, 7e-5 for the USD/JPY gamma).  Local vol, rebuilt from
    // each bumped surface, reprices the option, so these are its greeks too,
    // without the noise a local-vol price would add (its gamma was 17% out
    // here on 100 points, from rebuilding the surface at each bumped spot)
    for (const FxMarketQuotes& quotes : {FxMarketQuotes::eurusd(), FxMarketQuotes::usdjpy()}) {
        FxMarket mkt(quotes);
        const FxPairMarket market = mkt.pairMarket();
        const auto black = market.blackProcess();
        const Date expiry = mkt.expiry3M;
        const Real S = market.spot();
        const Real Bd = black->riskFreeRate()->discount(expiry);
        const Real F = S * black->dividendYield()->discount(expiry) / Bd;
        for (Real moneyness : {0.95, 1.0, 1.05}) {
            const Option::Type type = moneyness < 1.0 ? Option::Put : Option::Call;
            const Real K = moneyness * F;
            auto C = [&](Real k) {
                const Real variance = black->blackVolatility()->blackVariance(expiry, k);
                return Bd * blackFormula(type, k, F, std::sqrt(variance));
            };
            auto option =
                ext::make_shared<VanillaOption>(ext::make_shared<PlainVanillaPayoff>(type, K),
                                                ext::make_shared<EuropeanExercise>(expiry));
            const FxVanillaBumpRisk risk(option, market, /*notional=*/1.0, /*spotBump=*/1.0e-4);
            const FxVanillaGreeks g = risk.calculate(FxGreekModel::StickyDelta);

            const Real h = 1.0e-4 * K;
            const Real dCdK = (C(K + h) - C(K - h)) / (2.0 * h);
            const Real d2CdK2 = (C(K + h) - 2.0 * C(K) + C(K - h)) / (h * h);
            const Real gammaS = g.spotGamma / (0.01 * S);
            BOOST_CHECK_CLOSE(g.npv, C(K), 1.0e-10);
            BOOST_CHECK_CLOSE(S * g.spotDelta, C(K) - K * dCdK, 1.0e-3);
            BOOST_CHECK_CLOSE(S * S * gammaS, K * K * d2CdK2, 2.0e-2);

        }
    }
}

// ─────────────────────────────────────────────────────────────────────────────
//  Frozen local-vol delta, gamma and vanna are the solver's
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testFrozenLocalVolGreeksFromTheSolver) {
    BOOST_TEST_MESSAGE("Testing frozen local-vol greeks from the finite-difference solver...");

    const Real notional = 1.0e6;
    auto callAt = [](const FxMarket& mkt, Real moneyness) {
        return ext::make_shared<VanillaOption>(
            ext::make_shared<PlainVanillaPayoff>(Option::Call,
                                                 moneyness * mkt.surface->fwd(mkt.expiry3M)),
            ext::make_shared<EuropeanExercise>(mkt.expiry3M));
    };
    const auto frozen = FxGreekModel::FrozenLocalVol;

    // With a flat smile, local vol is flat and the greeks are Black's (a
    // quadratic smile fits flat quotes exactly; SABR's expansion breaks down
    // as its vol of vol goes to zero)
    {
        FxMarketQuotes quotes = FxMarketQuotes::eurusd();
        quotes.vols = {{0.09, 0.0, 0.0, 0.0, 0.0}, {0.09, 0.0, 0.0, 0.0, 0.0}};
        FxMarket mkt(quotes);
        for (Real moneyness : {0.95, 1.0, 1.05}) {
            const FxVanillaBumpRisk risk(callAt(mkt, moneyness),
                                         mkt.pairMarket(FxSmileModel::Quadratic), notional, 0.001,
                                         0.01, 0.001, 0.001, 200, 200);
            const FxVanillaGreeks lv = risk.calculate(frozen);
            const FxVanillaGreeks bs = risk.calculate(FxGreekModel::StickyStrike);
            BOOST_TEST_MESSAGE("  flat smile, " << moneyness << " F: gamma " << lv.spotGamma
                                                << " against Black's " << bs.spotGamma);
            // to 0.02% on 200 points (0.14% for the at-the-money vanna, which
            // is close to zero)
            BOOST_CHECK_CLOSE(lv.spotDelta, bs.spotDelta, 0.05);
            BOOST_CHECK_CLOSE(lv.spotGamma, bs.spotGamma, 0.05);
            BOOST_CHECK_CLOSE(lv.vanna, bs.vanna, 0.3);
        }
    }

    // With skew, the gamma converges as the grid is refined, and agrees with
    // a second difference of QuantLib's own finite-difference engine on the
    // frozen local vol, over a spot bump of several of its cells
    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const auto option = callAt(mkt, 1.0);
    std::map<Size, FxVanillaGreeks> greeks;
    for (Size n : {100, 200, 400})
        greeks[n] = FxVanillaBumpRisk(option, market, notional, 0.001, 0.01, 0.001, 0.001, n, n)
                        .calculate(frozen);
    const Real gamma = greeks[400].spotGamma;
    BOOST_CHECK_CLOSE(greeks[100].spotGamma, gamma, 1.0);
    BOOST_CHECK_CLOSE(greeks[200].spotGamma, gamma, 0.2);
    BOOST_CHECK_CLOSE(greeks[200].spotDelta, greeks[400].spotDelta, 0.05);

    // delta and gamma do not depend on the spot bump, which frozen local vol
    // does not use
    const FxVanillaGreeks coarse = FxVanillaBumpRisk(option, market, notional, 0.01, 0.01, 0.001,
                                                     0.001, 200, 200)
                                       .calculate(frozen);
    BOOST_CHECK_EQUAL(coarse.spotDelta, greeks[200].spotDelta);
    BOOST_CHECK_EQUAL(coarse.spotGamma, greeks[200].spotGamma);

    const FxVanillaBumpRisk risk(option, market, notional);
    const Real S = market.spot();
    const Time T = market.blackProcess()->time(mkt.expiry3M);
    std::vector<Time> times;
    for (Size i = 1; i <= 25; ++i)
        times.push_back(T * i / 25.0);
    times.back() = T - 2.0e-4;
    std::vector<Real> strikes;
    const Real halfWidth = 3.5 * 0.085 * std::sqrt(T);
    for (Size j = 0; j < 50; ++j)
        strikes.push_back(S * std::exp(halfWidth * (2.0 * j / 49.0 - 1.0)));
    const auto localVol = risk.buildFixedLocalVolSurface(times, strikes);
    localVol->enableExtrapolation();
    const auto black = market.blackProcess();
    auto value = [&](Real spot) {
        option->setPricingEngine(ext::make_shared<FxFdBlackScholesVanillaEngine>(
            ext::make_shared<GeneralizedBlackScholesProcess>(
                makeQuoteHandle(spot), black->dividendYield(), black->riskFreeRate(),
                black->blackVolatility(), Handle<LocalVolTermStructure>(localVol)),
            400, 400));
        return option->NPV() * notional;
    };
    const Real ds = 0.005 * S;
    const Real bumped = (value(S + ds) - 2.0 * value(S) + value(S - ds)) / (ds * ds) * 0.01 * S;
    BOOST_CHECK_CLOSE(gamma, bumped, 0.5);

    // ...and it is the model's: 60% above Black's here, short-dated local
    // vols being convex in the strike as the smile, held in delta, steepens
    // in it towards today
    const FxVanillaGreeks bs = risk.calculate(FxGreekModel::StickyStrike);
    BOOST_CHECK_GT(gamma, 1.4 * bs.spotGamma);
}

BOOST_AUTO_TEST_CASE(testEarlyExerciseGreeks) {
    BOOST_TEST_MESSAGE("Testing FX vanilla greeks with early exercise...");

    // an American EUR put on EUR/USD, worth exercising early with the USD
    // rate above the EUR one: priced with local vol in every model
    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Real K = mkt.surface->fwd(mkt.expiry3M);
    auto payoff = ext::make_shared<PlainVanillaPayoff>(Option::Put, K);
    auto american = ext::make_shared<VanillaOption>(
        payoff, ext::make_shared<AmericanExercise>(mkt.today, mkt.expiry3M));
    auto european =
        ext::make_shared<VanillaOption>(payoff, ext::make_shared<EuropeanExercise>(mkt.expiry3M));
    const Real notional = 1.0e6;
    const FxVanillaBumpRisk risk(american, market, notional, 0.001, 0.01, 0.001, 0.001, 50, 50);

    // no single implied vol to hold
    BOOST_CHECK_THROW(risk.calculate(FxGreekModel::StickyStrike), Error);

    const FxVanillaGreeks sd = risk.calculate(FxGreekModel::StickyDelta);
    const FxVanillaGreeks lv = risk.calculate(FxGreekModel::FrozenLocalVol);
    const FxVanillaGreeks eu = FxVanillaBumpRisk(european, market, notional).calculate();
    BOOST_TEST_MESSAGE("  American " << sd.npv << ", European " << eu.npv);
    BOOST_CHECK_GT(sd.npv, eu.npv);
    BOOST_CHECK_EQUAL(lv.npv, sd.npv);
    BOOST_CHECK_EQUAL(lv.vega, sd.vega);
    BOOST_CHECK_LT(sd.spotDelta, 0.0);
    BOOST_CHECK_LT(lv.spotDelta, 0.0);
    BOOST_CHECK_GT(sd.spotGamma, 0.0);
    BOOST_CHECK_GT(lv.spotGamma, 0.0);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Premium-adjusted greeks
// ─────────────────────────────────────────────────────────────────────────────

namespace {

    // a desk's blend of two models, weighted: a greek model is an object,
    // and may hold others
    class BlendedGreekModel : public FxGreekModel {
      public:
        BlendedGreekModel(ext::shared_ptr<FxGreekModel> a, ext::shared_ptr<FxGreekModel> b, Real w)
        : a_(std::move(a)), b_(std::move(b)), w_(w) {}
        std::string name() const override { return "blend"; }
        FxSpotGreeks
        spotGreeks(const FxVanillaRepricer& pricer, Real spotBump, Real volBump) const override {
            const FxSpotGreeks ga = a_->spotGreeks(pricer, spotBump, volBump),
                               gb = b_->spotGreeks(pricer, spotBump, volBump);
            auto mix = [&](Real x, Real y) { return w_ * x + (1.0 - w_) * y; };
            return {mix(ga.delta, gb.delta), mix(ga.gamma, gb.gamma), mix(ga.vanna, gb.vanna)};
        }

      private:
        ext::shared_ptr<FxGreekModel> a_, b_;
        Real w_;
    };

}

BOOST_AUTO_TEST_CASE(testGreekModelsAsStrategies) {
    BOOST_TEST_MESSAGE("Testing FX greek models as strategies...");

    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Real notional = 1.0e6;
    const Real F = mkt.surface->fwd(mkt.expiry3M);
    auto makeRisk = [&](Option::Type type, Real strike) {
        return FxVanillaBumpRisk(
            ext::make_shared<VanillaOption>(ext::make_shared<PlainVanillaPayoff>(type, strike),
                                            ext::make_shared<EuropeanExercise>(mkt.expiry3M)),
            market, notional);
    };

    for (Real moneyness : {0.97, 1.0, 1.03}) {
        const Option::Type type = moneyness < 1.0 ? Option::Put : Option::Call;
        const FxVanillaBumpRisk risk = makeRisk(type, moneyness * F);
        const FxVanillaGreeks ss = risk.calculate(FxGreekModel::StickyStrike);
        const FxVanillaGreeks sd = risk.calculate(FxGreekModel::StickyDelta);

        // the greeks at fixed spot are the model's no matter which
        const FxVanillaGreeks bartlett = risk.calculate(FxGreekModel::Bartlett);
        BOOST_CHECK_EQUAL(bartlett.npv, ss.npv);
        BOOST_CHECK_EQUAL(bartlett.vega, ss.vega);
        BOOST_CHECK_EQUAL(bartlett.theta, ss.theta);

        // the enum builds the same model as the class
        const FxVanillaGreeks bartlett2 = risk.calculate(
            FxSurfaceDynamicsGreekModel(ext::make_shared<FxModelImpliedDynamics>()));
        BOOST_CHECK_EQUAL(bartlett.spotDelta, bartlett2.spotDelta);
        BOOST_CHECK_EQUAL(bartlett.spotGamma, bartlett2.spotGamma);

        // with vols at fixed strikes held, the dynamics are sticky strike's:
        // Black's analytic delta and gamma, to the accuracy of central
        // differences over a 0.1% spot bump, about 1e-6 / (6 sigma^2 T)
        const FxVanillaGreeks ssDyn =
            risk.calculate(FxSurfaceDynamicsGreekModel(ext::make_shared<FxStickyStrikeDynamics>()));
        BOOST_CHECK_CLOSE(ssDyn.spotDelta, ss.spotDelta, 0.02);
        BOOST_CHECK_CLOSE(ssDyn.spotGamma, ss.spotGamma, 0.01);
        BOOST_CHECK_CLOSE(ssDyn.vanna, ss.vanna, 0.05);

        // the first-order slide of the smile in moneyness is close to the
        // surface rebuilt at the bumped spot, the market's sticky delta
        const FxVanillaGreeks sdDyn =
            risk.calculate(FxSurfaceDynamicsGreekModel(ext::make_shared<FxStickyDeltaDynamics>()));
        BOOST_TEST_MESSAGE("  " << moneyness << " F " << type << ": delta ss " << ss.spotDelta
                                << ", sd " << sd.spotDelta << ", sd dynamics " << sdDyn.spotDelta
                                << ", Bartlett " << bartlett.spotDelta << "; gamma ss "
                                << ss.spotGamma << ", sd " << sd.spotGamma << ", sd dynamics "
                                << sdDyn.spotGamma << ", Bartlett " << bartlett.spotGamma);
        BOOST_CHECK_SMALL((sdDyn.spotDelta - sd.spotDelta) / (sd.spotDelta - ss.spotDelta), 0.01);
        // ...and with its second-order term, so is the gamma
        const FxVanillaGreeks sdConvex = risk.calculate(
            FxSurfaceDynamicsGreekModel(ext::make_shared<FxStickyDeltaDynamics>(true)));
        BOOST_CHECK_CLOSE(sdConvex.spotGamma, sd.spotGamma, 0.02);

        // a blend of models is a model
        const FxVanillaGreeks blend =
            risk.calculate(BlendedGreekModel(makeFxGreekModel(FxGreekModel::StickyStrike),
                                             makeFxGreekModel(FxGreekModel::StickyDelta), 0.25));
        BOOST_CHECK_CLOSE(blend.spotDelta, 0.25 * ss.spotDelta + 0.75 * sd.spotDelta, 1.0e-10);
        BOOST_CHECK_EQUAL(blend.npv, ss.npv);
    }

    // at the forward, the skew stickiness ratio the SABR smile implies
    // gives Bartlett's delta: a model holding one number, e.g. measured
    // from history, in place of the smile's calibration
    {
        const FxVanillaBumpRisk risk = makeRisk(Option::Call, F);
        const auto section = market.smileSection(mkt.expiry3M, market.expiryQuotes(mkt.expiry3M));
        const Real ratio = fxSkewStickinessRatio(*section, FxModelImpliedDynamics());
        const FxVanillaGreeks bartlett = risk.calculate(FxGreekModel::Bartlett);
        const FxSurfaceDynamicsGreekModel skew(ext::make_shared<FxSkewStickinessDynamics>(ratio));
        const FxVanillaGreeks fromRatio = risk.calculate(skew);
        BOOST_TEST_MESSAGE("  SABR skew stickiness ratio " << ratio << "; " << skew.name());
        BOOST_CHECK_CLOSE(fromRatio.spotDelta, bartlett.spotDelta, 1.0e-3);
    }

    // a smile without implied dynamics has no Bartlett greeks
    {
        const FxVanillaBumpRisk risk(
            ext::make_shared<VanillaOption>(ext::make_shared<PlainVanillaPayoff>(Option::Call, F),
                                            ext::make_shared<EuropeanExercise>(mkt.expiry3M)),
            mkt.pairMarket(FxSmileModel::Svi), notional);
        BOOST_CHECK_THROW(risk.calculate(FxGreekModel::Bartlett), Error);
    }

    // a model that moves one implied vol needs a European option
    {
        const FxVanillaBumpRisk american(
            ext::make_shared<VanillaOption>(
                ext::make_shared<PlainVanillaPayoff>(Option::Put, F),
                ext::make_shared<AmericanExercise>(mkt.today, mkt.expiry3M)),
            market, notional, 0.001, 0.01, 0.001, 0.001, 50, 50);
        BOOST_CHECK_THROW(american.calculate(FxGreekModel::Bartlett), Error);
        BOOST_CHECK_NO_THROW(american.calculate(FxStickyDeltaGreekModel()));
    }

    std::ostringstream names;
    names << FxGreekModel::Bartlett << ", " << FxFrozenLocalVolGreekModel() << ", "
          << FxSurfaceDynamicsGreekModel(ext::make_shared<FxStickyDeltaDynamics>(true));
    BOOST_CHECK_EQUAL(names.str(),
                      "Bartlett, frozen local vol, sticky-delta dynamics with convexity");
}

namespace {

    // counts what a calculator is asked to compute
    class CountingCalculator : public FxVanillaGreekCalculator {
      public:
        explicit CountingCalculator(ext::shared_ptr<FxVanillaGreekCalculator> c)
        : c_(std::move(c)) {}
        std::string name() const override { return c_->name(); }
        bool handlesSmileGreeks(const FxVanillaRepricer& p, const FxGreekBumps& b) const override {
            return c_->handlesSmileGreeks(p, b);
        }
        bool handlesSpotGreeks(const FxVanillaRepricer& p,
                               const FxGreekModel& m,
                               const FxGreekBumps& b) const override {
            return c_->handlesSpotGreeks(p, m, b);
        }
        FxSmileGreeks smileGreeks(const FxVanillaRepricer& p,
                                  const FxGreekBumps& b) const override {
            ++smile;
            return c_->smileGreeks(p, b);
        }
        FxSpotGreeks spotGreeks(const FxVanillaRepricer& p,
                                const FxGreekModel& m,
                                const FxGreekBumps& b) const override {
            ++spot;
            return c_->spotGreeks(p, m, b);
        }
        mutable int smile = 0, spot = 0;

      private:
        ext::shared_ptr<FxVanillaGreekCalculator> c_;
    };

}

BOOST_AUTO_TEST_CASE(testGreekCalculatorsAgreeWithBumping) {
    BOOST_TEST_MESSAGE("Testing that FX greek calculators give the bumped greeks...");

    // forward deltas (EUR/USD), and premium-adjusted spot deltas with a
    // delta-neutral ATM (USD/JPY)
    for (const FxMarketQuotes& quotes : {FxMarketQuotes::eurusd(), FxMarketQuotes::usdjpy()}) {
        FxMarket mkt(quotes);
        const FxPairMarket market = mkt.pairMarket();
        const Real F = mkt.surface->fwd(mkt.expiry3M);
        // one calculator for every position on the market
        auto calculator =
            ext::make_shared<CountingCalculator>(ext::make_shared<FxBlackGreekCalculator>(market));
        for (Real moneyness : {0.95, 1.0, 1.05}) {
            for (Option::Type type : {Option::Call, Option::Put}) {
                auto option = ext::make_shared<VanillaOption>(
                    ext::make_shared<PlainVanillaPayoff>(type, moneyness * F),
                    ext::make_shared<EuropeanExercise>(mkt.expiry3M));
                FxVanillaBumpRisk bumped(option, market), fast(option, market);
                fast.setGreekCalculators({calculator});
                for (FxGreekModel::Type model : {FxGreekModel::StickyStrike,
                                                 FxGreekModel::StickyDelta}) {
                    const int smileCalls = calculator->smile, spotCalls = calculator->spot;
                    const FxVanillaGreeks b = bumped.calculate(model), f = fast.calculate(model);
                    BOOST_CHECK_EQUAL(calculator->smile, smileCalls + 1);
                    BOOST_CHECK_EQUAL(calculator->spot, spotCalls + 1);
                    // the same markets, read rather than rebuilt
                    BOOST_CHECK_CLOSE(f.npv, b.npv, 1.0e-10);
                    BOOST_CHECK_CLOSE(f.vega, b.vega, 1.0e-8);
                    BOOST_CHECK_CLOSE(f.volga, b.volga, 1.0e-6);
                    BOOST_CHECK_CLOSE(f.theta, b.theta, 1.0e-8);
                    BOOST_CHECK_CLOSE(f.rega, b.rega, 1.0e-6);
                    BOOST_CHECK_CLOSE(f.sega, b.sega, 1.0e-6);
                    // sticky delta from strikes rather than rebuilt markets:
                    // the same values, to the precision of the rebuilds
                    BOOST_TEST_MESSAGE("  " << moneyness << " F " << type << ", " << model
                                            << ": delta " << f.spotDelta << " vs " << b.spotDelta
                                            << ", gamma " << f.spotGamma << " vs "
                                            << b.spotGamma << ", vanna " << f.vanna << " vs "
                                            << b.vanna);
                    BOOST_CHECK_CLOSE(f.spotDelta, b.spotDelta, 1.0e-5);
                    BOOST_CHECK_CLOSE(f.spotGamma, b.spotGamma, 1.0e-3);
                    BOOST_CHECK_CLOSE(f.vanna, b.vanna, 1.0e-3);
                    BOOST_CHECK_CLOSE(f.premiumAdjusted.spotDelta, b.premiumAdjusted.spotDelta,
                                      1.0e-4);
                }
            }
        }
    }

    // what the calculator does not handle is bumped
    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Real F = mkt.surface->fwd(mkt.expiry3M);
    auto calculator =
        ext::make_shared<CountingCalculator>(ext::make_shared<FxBlackGreekCalculator>(market));
    auto european = ext::make_shared<VanillaOption>(
        ext::make_shared<PlainVanillaPayoff>(Option::Call, F),
        ext::make_shared<EuropeanExercise>(mkt.expiry3M));
    auto check = [&](const FxVanillaBumpRisk& risk, const FxGreekModel& model, int smileCalls,
                     int spotCalls, const std::string& what) {
        FxVanillaBumpRisk fast = risk;
        fast.setGreekCalculators({calculator});
        calculator->smile = calculator->spot = 0;
        const FxVanillaGreeks f = fast.calculate(model), b = risk.calculate(model);
        BOOST_CHECK_MESSAGE(calculator->smile == smileCalls && calculator->spot == spotCalls,
                            what << ": " << calculator->smile << " smile and " << calculator->spot
                                 << " spot calculations");
        // whatever was bumped is exactly the bumped result
        if (smileCalls == 0)
            BOOST_CHECK_EQUAL(f.vega, b.vega);
        if (spotCalls == 0)
            BOOST_CHECK_EQUAL(f.spotDelta, b.spotDelta);
    };
    // other spot dynamics
    check(FxVanillaBumpRisk(european, market, 1.0e6, 0.001, 0.01, 0.001, 0.001, 50, 50),
          FxFrozenLocalVolGreekModel(), 1, 0, "frozen local vol");
    check(FxVanillaBumpRisk(european, market),
          FxSurfaceDynamicsGreekModel(ext::make_shared<FxModelImpliedDynamics>()), 1, 0,
          "Bartlett");
    // other bumps: the shared surfaces are shifted by others
    check(FxVanillaBumpRisk(european, market, 1.0e6, 0.001, 0.005), FxStickyDeltaGreekModel(), 0,
          0, "another vol bump");
    check(FxVanillaBumpRisk(european, market, 1.0e6, 0.001, 0.01, 0.002), FxStickyDeltaGreekModel(),
          0, 1, "another risk-reversal bump");
    // another market, even an equal one: the surfaces are not its own
    check(FxVanillaBumpRisk(european, market.withSpot(market.spot())), FxStickyDeltaGreekModel(),
          0, 0, "another market");
    // early exercise
    check(FxVanillaBumpRisk(ext::make_shared<VanillaOption>(
                                ext::make_shared<PlainVanillaPayoff>(Option::Put, F),
                                ext::make_shared<AmericanExercise>(mkt.today, mkt.expiry3M)),
                            market, 1.0e6, 0.001, 0.01, 0.001, 0.001, 50, 50),
          FxStickyDeltaGreekModel(), 0, 0, "early exercise");
    // and a calculator that handles nothing fails if asked anyway
    const FxVanillaRepricer pricer(european, market.withSpot(market.spot()));
    BOOST_CHECK_THROW(calculator->smileGreeks(pricer, {0.001, 0.01, 0.001, 0.001}), Error);
}

BOOST_AUTO_TEST_CASE(testVolQuoteSensitivities) {
    BOOST_TEST_MESSAGE("Testing FX vanilla vegas to each vol quote...");

    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const auto shifts = fxBucketedShifts(market);
    // 3M and 6M, each an ATM and 25- and 10-delta RRs and BFs
    BOOST_REQUIRE_EQUAL(shifts.size(), 10U);
    BOOST_CHECK_EQUAL(shifts[0].name, "3M ATM");
    BOOST_CHECK_EQUAL(shifts[1].name, "3M 25RR");
    BOOST_CHECK_EQUAL(shifts[9].name, "6M 10BF");

    // the markets moved by each quote are built once, for every position
    const FxVolQuoteSensitivities sensitivities(market, shifts, {1.0e-3});
    const Real step = 1.0e-3;
    // between the pillars, and on the first
    for (const Date& expiry : {mkt.today + 4 * Months, mkt.expiry3M}) {
        const Real F = mkt.surface->fwd(expiry);
        for (Real moneyness : {0.95, 1.0, 1.05}) {
            const Option::Type type = moneyness < 1.0 ? Option::Put : Option::Call;
            auto option = ext::make_shared<VanillaOption>(
                ext::make_shared<PlainVanillaPayoff>(type, moneyness * F),
                ext::make_shared<EuropeanExercise>(expiry));
            const Real notional = 1.0e6;
            const std::vector<Real> vegas = sensitivities.vanillaVegas(*option, notional);
            const FxVanillaRepricer pricer(option, market, notional);
            Real atmVegas = 0.0;
            std::ostringstream row;
            for (Size i = 0; i < shifts.size(); ++i) {
                // bump-and-reval of the quote, the surface rebuilt
                const Real up = pricer.value(market.withQuotes(
                               shifts[i].applied(market.quotes(), step))),
                           down = pricer.value(market.withQuotes(
                               shifts[i].applied(market.quotes(), -step)));
                const Real bumped = (up - down) / (2.0 * step) * 0.01;
                row << " " << shifts[i].name << " " << vegas[i];
                // Black vega times the vol's change is the first-order
                // change of the price; the bumped one also has volga times
                // the vol's convexity in the quote, of the bump's order
                // (up to 3e-4 here, on the 10-delta butterflies)
                BOOST_CHECK_SMALL(vegas[i] - bumped, 1.0e-3 * std::fabs(bumped) + 1.0e-6);
                if (i % 5 == 0)
                    atmVegas += vegas[i];
            }
            BOOST_TEST_MESSAGE("  " << io::iso_date(expiry) << " " << moneyness << " F:"
                                    << row.str());
            // a parallel shift of the ATMs is the sum of the ATM quotes' shifts
            const FxVolQuoteSensitivities parallel(market, {fxParallelAtmShift(market)}, {step});
            BOOST_CHECK_CLOSE(parallel.vanillaVegas(*option, notional)[0], atmVegas, 0.1);
            if (expiry == mkt.expiry3M) {
                // on the first pillar, the vols are its smile's: the 6M
                // quotes do not move them
                for (Size i = 5; i < shifts.size(); ++i)
                    BOOST_CHECK_SMALL(vegas[i], 1.0e-6);
            }
        }
    }
    BOOST_CHECK_THROW(
        sensitivities.vanillaVegas(VanillaOption(
            ext::make_shared<PlainVanillaPayoff>(Option::Put, market.spot()),
            ext::make_shared<AmericanExercise>(mkt.today, mkt.expiry3M))),
        Error);
}

BOOST_AUTO_TEST_CASE(testPremiumAdjustedBlackGreeks) {
    BOOST_TEST_MESSAGE("Testing FX premium-adjusted greeks against Black...");

    // USD/JPY, the premium in USD: with sticky strike, the greeks are
    // Black's at the option's vol.  Per unit of notional, a call's (put's)
    // spot delta is B_f N(d1) (-B_f N(-d1)) and its forward delta N(d1)
    // (-N(-d1)); its premium-adjusted spot delta is B_d (K/S) N(d2)
    // (-B_d (K/S) N(-d2)) and forward delta (K/F) N(d2) (-(K/F) N(-d2)),
    // Reiswich and Wystup (2010), whose change per 1% spot move is
    // 0.01 B_d (K/S) [n(d2)/(sigma sqrt(T)) - w N(w d2)]
    FxMarket mkt(FxMarketQuotes::usdjpy());
    const Real notional = 1.0e6;   // USD
    const Real S = mkt.spot->value();
    const auto& process = mkt.tradingTimeProcess;
    const Real Bd = process->riskFreeRate()->discount(mkt.expiry3M);
    const Real Bf = process->dividendYield()->discount(mkt.expiry3M);
    const Real F = S * Bf / Bd;
    const CumulativeNormalDistribution N;
    const NormalDistribution n;

    struct Case { Option::Type type; Real strike; };
    // ATM forward, out of the money and deep in the money
    for (const Case& c : {Case{Option::Call, F}, Case{Option::Put, F},
                          Case{Option::Call, 1.04 * F}, Case{Option::Put, 0.96 * F},
                          Case{Option::Call, 0.85 * F}}) {
        auto option = ext::make_shared<VanillaOption>(
            ext::make_shared<PlainVanillaPayoff>(c.type, c.strike),
            ext::make_shared<EuropeanExercise>(mkt.expiry3M));
        FxVanillaBumpRisk riskCalc(option, mkt.pairMarket(),
                                   notional);
        const FxVanillaGreeks g =
            riskCalc.calculate(FxGreekModel::StickyStrike);
        const FxPremiumAdjustedGreeks& pa = g.premiumAdjusted;

        const Real K = c.strike;
        const Real w = (c.type == Option::Call) ? 1.0 : -1.0;
        const Real stdDev = std::sqrt(process->blackVolatility()->blackVariance(mkt.expiry3M, K));
        const Real d1 = std::log(F / K) / stdDev + 0.5 * stdDev;
        const Real d2 = d1 - stdDev;
        const Real delta = notional * w * Bd * (K / S) * N(w * d2);
        const Real gamma =
            0.01 * notional * Bd * (K / S) * (n(d2) / stdDev - w * N(w * d2));

        BOOST_TEST_INFO("type " << c.type << ", strike " << K);
        // plain deltas: amounts of USD, spot and forward
        BOOST_CHECK_CLOSE(g.spotDelta, notional * w * Bf * N(w * d1), 0.01);
        BOOST_CHECK_CLOSE(g.fwdDelta, notional * w * N(w * d1), 0.01);
        // premium-adjusted
        BOOST_CHECK_CLOSE(pa.spotDelta, delta, 0.01);
        BOOST_CHECK_CLOSE(pa.fwdDelta, notional * w * (K / F) * N(w * d2), 0.01);
        BOOST_CHECK_CLOSE(pa.spotGamma, gamma, 0.1);
        BOOST_CHECK_CLOSE(pa.fwdGamma, gamma / Bf, 0.1);
        // the adjustment: the value in USD off the delta, vega / S off vanna
        BOOST_CHECK_CLOSE(pa.spotDelta, g.spotDelta - g.npv / S, 1.0e-10);
        BOOST_CHECK_CLOSE(pa.vanna, g.vanna - g.vega / S, 1.0e-10);
        // the premium makes the delta smaller in the size of a call, larger
        // in that of a put
        BOOST_CHECK_LT(pa.spotDelta, g.spotDelta);
        // deep in the money, a call's premium-adjusted gamma is negative:
        // as spot rises, the value in USD, V/S, grows faster than delta
        if (c.type == Option::Call && K < 0.9 * F) {
            BOOST_CHECK_GT(g.spotGamma, 0.0);
            BOOST_CHECK_LT(pa.spotGamma, 0.0);
        }
    }

}

BOOST_AUTO_TEST_CASE(testPremiumAdjustedParity) {
    BOOST_TEST_MESSAGE("Testing FX premium-adjusted greeks: parity on a premium-adjusted "
                       "market...");

    // USD/JPY, its smile quoted in premium-adjusted deltas, with sticky-delta
    // greeks: markets rebuilt at the bumped spots
    FxMarket mkt(FxMarketQuotes::usdjpy());
    const Real notional = 1.0e6;
    const auto& process = mkt.tradingTimeProcess;
    const Real Bd = process->riskFreeRate()->discount(mkt.expiry3M);

    auto callOption = mkt.makeAtmCall();
    auto putOption = mkt.makeAtmPut();
    const Real K = ext::dynamic_pointer_cast<StrikedTypePayoff>(callOption->payoff())->strike();

    const FxVanillaGreeks call = FxVanillaBumpRisk(callOption, mkt.pairMarket(), notional)
                                     .calculate(FxGreekModel::StickyDelta);
    const FxVanillaGreeks put = FxVanillaBumpRisk(putOption, mkt.pairMarket(), notional)
                                    .calculate(FxGreekModel::StickyDelta);

    // plain greeks: the call's delta exceeds the put's by B_f per unit of
    // notional, and their gammas are equal: the call and the put are bumped
    // over the same markets, and meet parity to 1e-10 here
    const Real S = mkt.spot->value();
    const Real Bf = process->dividendYield()->discount(mkt.expiry3M);
    BOOST_CHECK_CLOSE(call.spotDelta - put.spotDelta, notional * Bf, 1.0e-4);
    BOOST_CHECK_CLOSE(call.fwdDelta - put.fwdDelta, notional, 1.0e-4);
    BOOST_CHECK_SMALL(call.spotGamma - put.spotGamma, 1.0e-6 * call.spotGamma);

    // premium-adjusted: the call's delta exceeds the put's by K B_d / S (in
    // forwards, K / F), and its gamma, per 1% spot move, falls short by
    // 0.01 K B_d / S
    const FxPremiumAdjustedGreeks& cpa = call.premiumAdjusted;
    const FxPremiumAdjustedGreeks& ppa = put.premiumAdjusted;
    const Real F = S * Bf / Bd;
    BOOST_CHECK_CLOSE(cpa.spotDelta - ppa.spotDelta, notional * K * Bd / S, 1.0e-4);
    BOOST_CHECK_CLOSE(cpa.fwdDelta - ppa.fwdDelta, notional * K / F, 1.0e-4);
    BOOST_CHECK_CLOSE(cpa.spotGamma - ppa.spotGamma, -0.01 * notional * K * Bd / S, 1.0e-4);
    // vanna: C - P does not depend on vol
    BOOST_CHECK_SMALL(cpa.vanna - ppa.vanna, 1.0e-6 * std::fabs(cpa.vanna));
}

// ─────────────────────────────────────────────────────────────────────────────
//  Test 8: Full 11-pillar SLV calibration and risk on a non-pillar tenor
//
//  Builds an 11-pillar EURUSD market (o/n through 2y), calibrates a Heston
//  stochastic vol model and the SLV leverage function on its trading-time
//  clock, then prices and risks a 4M ATM-forward call, between the 3M and 6M
//  pillars.
//
//  Checks:
//    - Heston RMSE < 1.5 vol pts
//    - SLV NPV > 0, delta (the calibration held) in (0, 1)
//    - vega (recalibrated on the bumped market) > 0, close to Black's
//    - SLV price close to the local-vol and Black prices
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testSLVCalibrationAndRisk) {
    BOOST_TEST_MESSAGE(
        "Testing FX local vol + SLV: full 11-pillar calibration and 4M risk...");

    const Date today = Date(2, January, 2024);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc = Actual365Fixed();
    const Handle<YieldTermStructure> usd(ext::make_shared<FlatForward>(today, 0.0525, dc));
    const Handle<YieldTermStructure> eur(ext::make_shared<FlatForward>(today, 0.0400, dc));
    const FxSettleConvention settlement(WeekendsOnly(), 2);
    const FxPairConventions conventions("EUR", "USD", settlement, FxExpiryCut(10),
                                        DeltaVolQuote::Fwd, DeltaVolQuote::AtmFwd,
                                        FxRrBfQuotes::SmileStrangle);
    // ATM vol rising from 6.2% at o/n to 10.0% at 2y, EUR put skew, convex smile
    const FxVolQuotes quotes(
        {1 * Days, 1 * Weeks, 2 * Weeks, 1 * Months, 2 * Months, 3 * Months, 6 * Months,
         9 * Months, 1 * Years, 18 * Months, 2 * Years},
        {0.25, 0.10},
        {0.0620, 0.0680, 0.0720, 0.0780, 0.0810, 0.0850, 0.0900, 0.0920, 0.0950, 0.0970, 0.1000},
        {{-0.0020, -0.0040}, {-0.0030, -0.0060}, {-0.0050, -0.0100}, {-0.0120, -0.0250},
         {-0.0130, -0.0265}, {-0.0140, -0.0280}, {-0.0160, -0.0310}, {-0.0170, -0.0330},
         {-0.0180, -0.0350}, {-0.0190, -0.0370}, {-0.0200, -0.0390}},
        {{0.0002, 0.0005}, {0.0003, 0.0007}, {0.0004, 0.0010}, {0.0040, 0.0090},
         {0.0042, 0.0092}, {0.0045, 0.0095}, {0.0050, 0.0105}, {0.0052, 0.0110},
         {0.0055, 0.0115}, {0.0058, 0.0120}, {0.0060, 0.0125}});
    const FxPairMarket market(today, conventions, 1.0850, eur, usd, quotes);

    // Heston on 5 tenors x 3 strikes around their settlement forwards, under
    // the Feller condition: the fit finds a vol of vol of 0.34 (kappa 3.7)
    std::vector<StochVolCalibrator::Pillar> hestonPillars;
    for (const Period& tenor : {1 * Months, 3 * Months, 6 * Months, 1 * Years, 2 * Years}) {
        const Real fwd = market.forward(fxExpiryDate(today, tenor, settlement));
        for (Real m : {0.95, 1.00, 1.05})
            hestonPillars.push_back({tenor, m * fwd});
    }
    HestonParams hp;
    hp.v0 = 0.078 * 0.078;
    hp.kappa = 1.50;
    hp.theta = 0.100 * 0.100;
    hp.sigma = 0.15;
    hp.rho = -0.25;
    auto fdmP = HestonSLVLeverageCalibrator::defaultParams();
    fdmP.xGrid = 101;
    fdmP.tMinStepsPerYear = 12;
    fdmP.tStepNumberDecay = 2.0;
    auto calibrated = [&](const FxPairMarket& m) {
        FxSLVPricingContext context(m);
        HestonCalibrator hestonCal(hp, EndCriteria(1000, 500, 1.0e-8, 1.0e-8, 1.0e-8),
                                   BlackCalibrationHelper::ImpliedVolError, {}, true);
        HestonSLVLeverageCalibrator levCal(fdmP);
        context.calibrate(hestonCal, levCal, hestonPillars, m.pillars().back());
        return context;
    };
    const FxSLVPricingContext ctx = calibrated(market);
    BOOST_CHECK_MESSAGE(ctx.hestonRmse() < 0.015,
                        "Heston RMSE too large: " << ctx.hestonRmse() * 100.0 << " vol pts");

    // ── a 4M ATM-forward call ───────────────────────────────────────────────
    const Date expiry4M = fxExpiryDate(today, 4 * Months, settlement);
    const Real fwd4M = market.forward(expiry4M);
    VanillaOption call4M(ext::make_shared<PlainVanillaPayoff>(Option::Call, fwd4M),
                         ext::make_shared<EuropeanExercise>(expiry4M));
    const FdmGridConfig grid{100, 100, 50, 0};
    auto slvValue = [&](const FxSLVPricingContext& c) {
        call4M.setPricingEngine(c.vanillaEngine(grid));
        return call4M.NPV();
    };
    const Real slvNpv = slvValue(ctx);
    BOOST_CHECK_MESSAGE(slvNpv > 0.0, "SLV 4M call NPV must be positive: " << slvNpv);

    // delta: the calibration held as the spot moves
    const Real S0 = market.spot(), ds = 0.0010;
    const Real slvDelta =
        (slvValue(ctx.withSpot(S0 + ds)) - slvValue(ctx.withSpot(S0 - ds))) / (2.0 * ds);
    BOOST_CHECK_MESSAGE(slvDelta > 0.0 && slvDelta < 1.0,
                        "SLV 4M call delta must be in (0, 1): " << slvDelta);

    // vega: the model recalibrated on markets with every ATM quote bumped,
    // as the market moves; close to Black's on the market's own surface
    const Real dv = 0.001;
    auto bumped = [&](Real shift) {
        FxVolQuotes q = market.quotes();
        for (auto& atm : q.atms)
            atm += shift;
        return market.withQuotes(q);
    };
    const FxPairMarket up = bumped(dv), down = bumped(-dv);
    const Real slvVega = (slvValue(calibrated(up)) - slvValue(calibrated(down))) / (2.0 * dv);
    call4M.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(up.blackProcess()));
    const Real blackUp = call4M.NPV();
    call4M.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(down.blackProcess()));
    const Real blackVega = (blackUp - call4M.NPV()) / (2.0 * dv);
    BOOST_CHECK_MESSAGE(slvVega > 0.0, "SLV 4M call vega must be positive: " << slvVega);
    // SLV reprices vanillas, so their vegas should agree; at this vol of vol
    // the leverage calibration falls short (11% here, 24% on a 51 x 51
    // grid): tighten once high vols of vol are calibrated
    BOOST_CHECK_CLOSE(slvVega, blackVega, 15.0);

    // ── SLV against local vol and Black ──────────────────────────────────────
    call4M.setPricingEngine(
        ext::make_shared<FxFdBlackScholesVanillaEngine>(market.localVolProcess(), 100, 100));
    const Real lvNpv = call4M.NPV();
    call4M.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(market.blackProcess()));
    const Real blackNpv = call4M.NPV();
    BOOST_TEST_MESSAGE("4M call: SLV " << slvNpv << ", local vol " << lvNpv << ", Black "
                                       << blackNpv << "; vega SLV " << slvVega << ", Black "
                                       << blackVega);
    // 2.6% here at this vol of vol, against under 0.1% at 0.15 (see
    // FxSLVModelTests' testSlvInTradingTimeRepricesVanillas)
    BOOST_CHECK_CLOSE(slvNpv, lvNpv, 3.0);
    BOOST_CHECK_CLOSE(slvNpv, blackNpv, 3.0);
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceFollowsQuotes) {
    BOOST_TEST_MESSAGE("Testing that the variance surface follows its market quotes...");

    FxMarket m;
    // between the pillars, so that an interpolated smile is built and cached
    const Date d(15, May, 2024);
    const Real strike = m.spot->value() * m.foreignTs->discount(d) / m.domesticTs->discount(d);
    const Volatility before = m.surface->blackVol(d, strike);

    Flag flag;
    flag.registerWith(m.surface);
    m.atmSQs[1]->setValue(m.atmSQs[1]->value() + 0.01);
    BOOST_CHECK(flag.isUp());
    const Volatility after = m.surface->blackVol(d, strike);
    BOOST_CHECK_MESSAGE(after > before + 0.001,
                        "vol did not follow the 6M ATM quote: " << before << " before, "
                                                                << after << " after");

    // the spot and the curves are observed too
    flag.lower();
    m.spotSQ->setValue(m.spotSQ->value() * 1.01);
    BOOST_CHECK(flag.isUp());
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceAtmVariance) {
    BOOST_TEST_MESSAGE("Testing ATM variance of the variance surface in trading time...");

    FxMarket m;
    auto tau = [&](const Date& d) { return m.timeTs->tradingTime(d); };
    const Real var3M = m.surface->atmVar(m.expiry3M), var6M = m.surface->atmVar(m.expiry6M);

    // at the pillars, the pillar sections' ATM vols over calendar time
    for (Size i = 0; i < m.pillars.size(); ++i) {
        TestSmileSection pillar(
            m.pillars[i], m.spot,
            ext::make_shared<FxRrBfQuotes>(m.atms[i], m.rrs[i], m.bfs[i], m.deltas, m.flyType),
            m.foreignTs, m.domesticTs, m.deltaType, m.atmType, Actual365Fixed(),
            FxSettleConvention(WeekendsOnly(), 2), m.today);
        const Time T = m.dc.yearFraction(m.today, m.pillars[i]);
        BOOST_CHECK_SMALL(std::sqrt(m.surface->atmVar(m.pillars[i]) / T) - pillar.atmVol(), 1.0e-12);
    }

    // between them, linear in trading time
    const Date mid(15, May, 2024);
    const Real w = (tau(mid) - tau(m.expiry3M)) / (tau(m.expiry6M) - tau(m.expiry3M));
    BOOST_CHECK_SMALL(m.surface->atmVar(mid) - ((1.0 - w) * var3M + w * var6M), 1.0e-12);

    // before the first pillar, proportional to trading time, so a weekend's
    // two days at 0.2 accrue 0.4 of a business day's variance
    const Date saturday(3, February, 2024), monday(5, February, 2024), tuesday(6, February, 2024);
    BOOST_CHECK_SMALL(m.surface->atmVar(saturday) - var3M * tau(saturday) / tau(m.expiry3M),
                      1.0e-12);
    BOOST_CHECK_CLOSE((m.surface->atmVar(monday) - m.surface->atmVar(saturday)) /
                          (m.surface->atmVar(tuesday) - m.surface->atmVar(monday)),
                      0.4, 1.0e-8);

    // after the last pillar, at the last pillar's rate per unit of trading time
    const Date later(2, October, 2024);
    BOOST_CHECK_SMALL(m.surface->atmVar(later) - var6M * tau(later) / tau(m.expiry6M), 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceReproducesPillars) {
    BOOST_TEST_MESSAGE("Testing that the variance surface reproduces its pillar smiles...");

    FxMarket m;
    for (Size i = 0; i < m.pillars.size(); ++i) {
        TestSmileSection pillar(
            m.pillars[i], m.spot,
            ext::make_shared<FxRrBfQuotes>(m.atms[i], m.rrs[i], m.bfs[i], m.deltas, m.flyType),
            m.foreignTs, m.domesticTs, m.deltaType, m.atmType, Actual365Fixed(),
            FxSettleConvention(WeekendsOnly(), 2), m.today);
        for (Real strike : {1.00, 1.05, 1.085, 1.12, 1.17})
            BOOST_CHECK_SMALL(m.surface->blackVariance(m.pillars[i], strike) - pillar.variance(strike),
                              1.0e-12);
    }
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceInTradingTime) {
    BOOST_TEST_MESSAGE("Testing that the variance surface accrues variance in trading time...");

    FxMarket m;
    // at a given forward moneyness, a weekend's two days at 0.2 accrue 0.4 of
    // a business day's variance, although the forward moves with the carry.
    // The nodes are separate smile fits to the scaled quotes: to 2e-5 of a
    // day's variance at the money, and about 0.5% of it in the wings
    const Date saturday(3, February, 2024), monday(5, February, 2024), tuesday(6, February, 2024);
    for (Real k : {0.93, 1.0, 1.07}) {
        auto w = [&](const Date& d) { return m.surface->blackVariance(d, k * m.surface->fwd(d)); };
        BOOST_CHECK_CLOSE((w(monday) - w(saturday)) / (w(tuesday) - w(monday)), 0.4,
                          k == 1.0 ? 1.0e-2 : 1.0);
    }

    // through the pillars and beyond, variance at a given forward moneyness
    // never decreases, up to the fitting noise between nodes, and grows at
    // a bounded rate; far in the wings of the first day's smile the rate
    // is high but finite
    const Time dt = 1.0e-4;
    for (Real k : {0.93, 1.0, 1.07}) {
        for (Time t = dt; t < 0.55; t += dt) {
            const Real w1 = m.surface->blackVariance(t, k * m.surface->fwd(t), true);
            const Real w2 = m.surface->blackVariance(t + dt, k * m.surface->fwd(t + dt), true);
            const Real rate = (w2 - w1) / dt;
            if (rate < -1.0e-7 || rate > 0.3) {
                BOOST_ERROR("moneyness " << k << ": variance rate " << rate << " at time " << t);
                break;
            }
        }
    }

    BOOST_CHECK_THROW(FxVarianceSurface(testSmileModel, FxVolInterpolation::Ncp,
                          m.today, m.spot, m.pillars, m.atms, m.rrs, m.bfs, m.deltas, m.foreignTs,
                          m.domesticTs, m.timeTs, m.pairConventions(), WeekendsOnly(), Following,
                          true, 0.0),
                      Error);
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceEventBetweenPillars) {
    BOOST_TEST_MESSAGE("Testing that the variance surface jumps at an event between pillars...");

    FxMarket m;
    const Date eventDate(10, April, 2024);  // a Wednesday between the pillars
    const Real timeOfDay = 13.0 / 24.0, size = 2.0;
    auto timeTs = Handle<TradingTimeTermStructure>(ext::make_shared<TradingTimeTermStructure>(
        m.today, WeekendsOnly(), 0.2,
        std::vector<ext::shared_ptr<TradingTimeEvent>>{ext::make_shared<JumpTradingTimeEvent>(
            eventDate, timeOfDay, makeQuoteHandle(size))}));
    auto surface = ext::make_shared<FxVarianceSurface>(testSmileModel, FxVolInterpolation::Ncp,
        m.today, m.spot, m.pillars, m.atms, m.rrs, m.bfs, m.deltas, m.foreignTs, m.domesticTs, timeTs,
        m.pairConventions());
    // the jump adds trading time at the rate variance accrues around it; all
    // the times below are on the event's day, with the same forward, and in
    // calendar time, where the event takes no time
    const Time te = (eventDate - m.today + timeOfDay) / 365.0, eps = 1.0e-7;
    const Real fwd = surface->fwd(eventDate);
    auto w = [&](Time t) { return surface->blackVariance(timeTs->tradingTime(t), fwd, true); };
    const Real jump = w(te + eps) - w(te - eps);
    const Time t0 = te - 0.5 / 365.0;  // earlier on the same day
    const Real rate = (w(te - eps) - w(t0)) / (timeTs->tradingTime(te - eps) - timeTs->tradingTime(t0));
    BOOST_CHECK_MESSAGE(std::fabs(jump / (rate * size / 365.0) - 1.0) < 1.0e-4,
                        "variance jump " << jump << " at the event, expected "
                                         << rate * size / 365.0);
    // and nothing elsewhere: just the ordinary accrual
    const Time t1 = te - 0.25 / 365.0;
    BOOST_CHECK_SMALL(w(t1) - w(t1 - eps) - rate * eps, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceShortAndLongTenors) {
    BOOST_TEST_MESSAGE("Testing NCP interpolation at very short and very long tenors...");

    FxMarket m;
    auto q = [](Real v) { return makeQuoteHandle(v); };
    auto surfaceWith = [&](const std::vector<Date>& pillars, Real atm, Real rr25, Real bf25) {
        std::vector<Handle<Quote>> atms;
        std::vector<std::vector<Handle<Quote>>> rrs, bfs;
        for (Size i = 0; i < pillars.size(); ++i) {
            atms.push_back(q(atm));
            rrs.push_back({q(rr25), q(1.8 * rr25)});
            bfs.push_back({q(bf25), q(3.2 * bf25)});
        }
        return FxVarianceSurface(testSmileModel, FxVolInterpolation::Ncp,
            m.today, m.spot, pillars, atms, rrs, bfs, m.deltas, m.foreignTs, m.domesticTs, m.timeTs,
            m.pairConventions());
    };

    // between O/N and 1W at 7%, the std dev at the nodes is below 0.01
    const auto shortEnd = surfaceWith({m.today + 1, m.today + 7}, 0.07, -0.005, 0.002);
    for (Integer days : {3, 5}) {
        const Date d = m.today + days;
        const Volatility vol = shortEnd.blackVol(d, shortEnd.fwd(d));
        BOOST_CHECK_MESSAGE(vol > 0.05 && vol < 0.10, "vol " << vol << " after " << days << " days");
    }

    // between 1Y and 5Y at 35%, the std dev at the nodes is above 0.5
    const auto longEnd = surfaceWith({Date(2, January, 2025), Date(2, January, 2029)}, 0.35, -0.03, 0.01);
    const Date d(3, January, 2027);
    const Volatility vol = longEnd.blackVol(d, longEnd.fwd(d));
    BOOST_CHECK_MESSAGE(vol > 0.25 && vol < 0.45, "vol " << vol << " after three years");
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceTradingTimeReference) {
    BOOST_TEST_MESSAGE("Testing that the variance surface and its trading time share a reference date...");

    FxMarket m;
    auto surfaceWith = [&](const Handle<TradingTimeTermStructure>& timeTs) {
        return FxVarianceSurface(testSmileModel, FxVolInterpolation::Ncp,
            m.today, m.spot, m.pillars, m.atms, m.rrs, m.bfs, m.deltas, m.foreignTs, m.domesticTs, timeTs,
            m.pairConventions());
    };
    const Date d(15, May, 2024);

    // a fixed trading-time curve from another date
    const auto shifted = surfaceWith(Handle<TradingTimeTermStructure>(
        ext::make_shared<TradingTimeTermStructure>(m.today - 3, WeekendsOnly(), 0.2)));
    BOOST_CHECK_THROW(shifted.blackVariance(d, m.spot->value()), Error);

    // a floating one agrees until the evaluation date moves
    const auto floating = surfaceWith(Handle<TradingTimeTermStructure>(
        ext::make_shared<TradingTimeTermStructure>(WeekendsOnly(), 0.2)));
    const Real before = floating.blackVariance(d, m.spot->value());
    BOOST_CHECK_SMALL(before - m.surface->blackVariance(d, m.spot->value()), 1.0e-15);
    // moving the evaluation date must not throw; using the surface then does
    BOOST_CHECK_NO_THROW(Settings::instance().evaluationDate() = m.today + 1);
    BOOST_CHECK_THROW(floating.blackVariance(d, m.spot->value()), Error);
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceSettlementForward) {
    BOOST_TEST_MESSAGE("Testing that the variance surface uses settlement forwards throughout...");

    FxMarket m;
    const FxSettleConvention settlement(WeekendsOnly(), 2);

    // at the pillars, the pillar sections' own forwards
    for (Size i = 0; i < m.pillars.size(); ++i) {
        TestSmileSection pillar(
            m.pillars[i], m.spot,
            ext::make_shared<FxRrBfQuotes>(m.atms[i], m.rrs[i], m.bfs[i], m.deltas, m.flyType),
            m.foreignTs, m.domesticTs, m.deltaType, m.atmType, Actual365Fixed(), settlement, m.today);
        BOOST_CHECK_CLOSE(m.surface->fwd(m.pillars[i]), pillar.forward(), 1.0e-12);
    }

    // a Friday expiry delivers on Tuesday, two days later than the time
    // to expiry alone would give
    const Date friday(12, April, 2024);
    const Date spotDate = settlement.valueDate(m.today), delivery = settlement.valueDate(friday);
    BOOST_CHECK_EQUAL(delivery, Date(16, April, 2024));
    const Real expected = m.spot->value() *
                          (m.foreignTs->discount(delivery) / m.foreignTs->discount(spotDate)) /
                          (m.domesticTs->discount(delivery) / m.domesticTs->discount(spotDate));
    BOOST_CHECK_CLOSE(m.surface->fwd(friday), expected, 1.0e-12);
    const Time tFriday = m.surface->timeFromReference(friday);
    BOOST_CHECK_CLOSE(m.surface->fwd(tFriday), expected, 1.0e-12);
    // every option expiring on Friday delivers on Tuesday: the forward
    // holds through the day and steps at midnight
    BOOST_CHECK_CLOSE(m.surface->fwd(tFriday + 0.5 / 365.0), expected, 1.0e-12);
    BOOST_CHECK_CLOSE(m.surface->fwd(tFriday + 1.0 / 365.0), m.surface->fwd(friday + 1), 1.0e-12);

    // curves referenced to the spot date give the same surface
    const Handle<YieldTermStructure> eurFromSpot(
        ext::make_shared<FlatForward>(2, WeekendsOnly(), 0.24, m.dc));
    const Handle<YieldTermStructure> usdFromSpot(
        ext::make_shared<FlatForward>(2, WeekendsOnly(), 0.2525, m.dc));
    BOOST_REQUIRE_EQUAL(eurFromSpot->referenceDate(), spotDate);
    FxVarianceSurface fromSpot(testSmileModel, FxVolInterpolation::Ncp,
        m.today, m.spot, m.pillars, m.atms, m.rrs, m.bfs, m.deltas, eurFromSpot, usdFromSpot,
        m.timeTs, m.pairConventions());
    for (const Date& d : {Date(20, February, 2024), friday, Date(15, May, 2024)}) {
        BOOST_CHECK_CLOSE(fromSpot.fwd(d), m.surface->fwd(d), 1.0e-12);
        for (Real k : {0.95, 1.0, 1.05})
            BOOST_CHECK_CLOSE(fromSpot.blackVol(d, k * fromSpot.fwd(d)),
                              m.surface->blackVol(d, k * m.surface->fwd(d)), 1.0e-9);
    }
}

BOOST_AUTO_TEST_CASE(testVarianceSurfaceNodeSpacing) {
    BOOST_TEST_MESSAGE("Testing variance surface nodes within a day...");

    FxMarket m;
    auto surfaceWith = [&](Time spacing) {
        return FxVarianceSurface(testSmileModel, FxVolInterpolation::Ncp,
            m.today, m.spot, m.pillars, m.atms, m.rrs, m.bfs, m.deltas, m.foreignTs, m.domesticTs,
            m.timeTs, m.pairConventions(),
            WeekendsOnly(), Following, true, spacing);
    };
    BOOST_CHECK_NO_THROW(surfaceWith(2.0 / 365.0));
#ifdef QL_HIGH_RESOLUTION_DATE
    // nodes every six hours: a same-day expiry, and agreement with daily
    // nodes up to the noise of refitting a smile at every node
    const auto sixHourly = surfaceWith(0.25 / 365.0);
    const Date sameDay(2, January, 2024, 16, 0, 0);
    const Volatility sameDayVol = sixHourly.blackVol(sameDay, sixHourly.fwd(sameDay));
    BOOST_CHECK_MESSAGE(sameDayVol > 0.05 && sameDayVol < 0.20,
                        "same-day vol " << sameDayVol);
    const Date midday(15, May, 2024, 12, 0, 0);
    for (Real k : {0.95, 1.0, 1.05})
        BOOST_CHECK_CLOSE(sixHourly.blackVariance(midday, k * sixHourly.fwd(midday)),
                          m.surface->blackVariance(midday, k * m.surface->fwd(midday)), 0.1);
#else
    // a node within a day needs a date with a time
    BOOST_CHECK_THROW(surfaceWith(0.25 / 365.0), Error);
#endif
}

BOOST_AUTO_TEST_CASE(testMakeFxLocalVolProcess) {
    BOOST_TEST_MESSAGE("Testing the FX local-vol process factory...");

    FxMarket m;  // its process comes from makeFxLocalVolProcess
    // the pieces it wires
    BOOST_REQUIRE(ext::dynamic_pointer_cast<FxSettlementForeignCurve>(
        m.process->dividendYield().currentLink()));
    const auto localVol =
        ext::dynamic_pointer_cast<FxLocalVolSurface>(m.process->localVolatility().currentLink());
    BOOST_REQUIRE(localVol);
    // the domestic curve, on the surface's clock
    for (const Date& d : {Date(3, February, 2024), m.expiry6M})
        BOOST_CHECK_CLOSE(m.process->riskFreeRate()->discount(d), m.domesticTs->discount(d),
                          1.0e-12);
    BOOST_CHECK(m.process->blackVolatility().currentLink() == m.surface);

    // a time within a day on the process's trading-time clock
    auto timeOn = [&](const Date& d, Real fraction) {
        return m.process->time(d) + fraction * (m.process->time(d + 1) - m.process->time(d));
    };
    // one forward for the process and the surface
    for (const Date& d : {Date(12, April, 2024), Date(13, April, 2024), m.expiry6M}) {
        const Time t = timeOn(d, 0.4);
        BOOST_CHECK_CLOSE(m.spot->value() * m.process->dividendYield()->discount(t) /
                              m.process->riskFreeRate()->discount(t),
                          m.surface->fwd(d), 1.0e-12);
    }
    // and local vol, in trading time, about that of the business days
    // around a weekend, although variance accrues there at a fifth of the rate
    auto localVolOn = [&](const Date& d) {
        return m.process->localVolatility()->localVol(timeOn(d, 0.5), 1.085, true);
    };
    const Real weekend = localVolOn(Date(3, February, 2024));
    const Real around = std::sqrt(localVolOn(Date(2, February, 2024)) * localVolOn(Date(5, February, 2024)));
    BOOST_CHECK_CLOSE(weekend / around, 1.0, 5.0);

    // without a fallback, undefined local vol fails; with one, it is counted
    const Date today(2, January, 2024);
    const DayCounter dc = Actual365Fixed();
    const Handle<YieldTermStructure> rates(ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<BlackVolTermStructure> falling(ext::make_shared<BlackVarianceCurve>(
        today, std::vector<Date>{today + 90, today + 180}, std::vector<Volatility>{0.20, 0.10}, dc,
        false));
    const Handle<Quote> one = makeQuoteHandle(1.0);
    const FxSettleConvention settlement(WeekendsOnly(), 2);
    const auto strict = makeFxLocalVolProcess(one, rates, rates, settlement, falling);
    BOOST_CHECK_THROW(strict->localVolatility()->localVol(120.0 / 365.0, 1.0, true), Error);
    const auto lenient = makeFxLocalVolProcess(one, rates, rates, settlement, falling, 0.3);
    BOOST_CHECK_EQUAL(lenient->localVolatility()->localVol(120.0 / 365.0, 1.0, true), 0.3);
    BOOST_CHECK_EQUAL(ext::dynamic_pointer_cast<FxLocalVolSurface>(
                          lenient->localVolatility().currentLink())->fallbacks(),
                      Size(1));
}

BOOST_AUTO_TEST_CASE(testFxSettlementForeignCurve) {
    BOOST_TEST_MESSAGE("Testing that the settlement foreign curve gives processes the settlement forward...");

    FxMarket m;
    // the process forward is the surface's settlement forward, through the
    // day and across weekends
    auto processForward = [&](Time t) {
        return m.spot->value() * m.process->dividendYield()->discount(t) /
               m.process->riskFreeRate()->discount(t);
    };
    BOOST_CHECK_CLOSE(processForward(0.0), m.spot->value(), 1.0e-12);
    for (const Date& d : {Date(4, January, 2024), Date(12, April, 2024), Date(13, April, 2024),
                          Date(15, April, 2024), m.expiry3M, Date(2, January, 2025)}) {
        const Time t = m.process->time(d);  // in trading time, as the process
        const Time day = m.process->time(d + 1) - t;
        for (Real hours : {0.0, 9.0, 23.0}) {
            const Time th = t + hours / 24.0 * day;  // within the day
            BOOST_CHECK_CLOSE(processForward(th), m.surface->fwd(d), 1.0e-12);
        }
        BOOST_CHECK_CLOSE(processForward(t), m.surface->fwd(d), 1.0e-12);
    }

    // it follows its curves
    RelinkableHandle<YieldTermStructure> foreign(m.foreignTs.currentLink());
    auto curve = ext::make_shared<FxSettlementForeignCurve>(foreign, m.domesticTs,
                                                           FxSettleConvention(WeekendsOnly(), 2));
    const Time t1Y = curve->timeFromReference(Date(2, January, 2025));
    const Real before = curve->discount(t1Y);
    Flag flag;
    flag.registerWith(curve);
    foreign.linkTo(ext::make_shared<FlatForward>(0, NullCalendar(), 0.05, m.dc));
    BOOST_CHECK(flag.isUp());
    BOOST_CHECK(curve->discount(t1Y) < before);
}

BOOST_AUTO_TEST_CASE(testFxLocalVolSurfaceOverWeekends) {
    BOOST_TEST_MESSAGE("Testing Dupire local vol in trading time over weekends...");

    FxMarket m;
    FxLocalVolSurface lv(m.process->blackVolatility(), m.process->riskFreeRate(),
                         m.process->dividendYield(), m.process->stateVariable());
    lv.enableExtrapolation();

    // defined and positive four times a day for three months, and at the
    // money about the same over weekends, where variance accrues at a fifth
    // of the rate, as on business days
    Size weekend = 0, weekday = 0;
    Real weekendMin = QL_MAX_REAL, weekdayMin = QL_MAX_REAL;
    for (Real strike : {1.03, 1.06, 1.085, 1.11, 1.14}) {
        for (Size i = 0; i < 90; ++i) {
            const Date d = m.today + Integer(i);
            const Time t0 = m.process->time(d), t1 = m.process->time(d + 1);
            for (Real fraction : {0.125, 0.375, 0.625, 0.875}) {
                Volatility vol = Null<Volatility>();
                BOOST_REQUIRE_NO_THROW(vol = lv.localVol(t0 + fraction * (t1 - t0), strike, true));
                BOOST_CHECK(vol > 0.0);
                if (d.weekday() == Saturday || d.weekday() == Sunday) {
                    if (strike == 1.085)
                        weekendMin = std::min(weekendMin, vol);
                    ++weekend;
                } else {
                    if (strike == 1.085)
                        weekdayMin = std::min(weekdayMin, vol);
                    ++weekday;
                }
            }
        }
    }
    BOOST_CHECK(weekend > 0 && weekday > 0);
    // in calendar time, weekend local vol would be about sqrt(0.2) of that
    // of business days; here the lowest is within 5% of theirs
    BOOST_CHECK_GT(weekendMin, 0.95 * weekdayMin);

    // QuantLib's Dupire on the same inputs agrees
    LocalVolSurface upstream(m.process->blackVolatility(), m.process->riskFreeRate(),
                             m.process->dividendYield(), m.process->stateVariable());
    upstream.enableExtrapolation();
    for (Real strike : {1.06, 1.085, 1.11}) {
        const Time t = m.process->time(Date(14, February, 2024)) + 0.3 / 365.0;  // that day
        BOOST_CHECK_CLOSE(lv.localVol(t, strike, true), upstream.localVol(t, strike, true), 1.0e-10);
    }

    // a floor, where given, applies over weekends too
    const Time saturday = 0.5 * (m.process->time(Date(3, February, 2024)) +
                                 m.process->time(Date(4, February, 2024)));
    const Volatility floor = 1.5 * lv.localVol(saturday, 1.085, true);
    FxLocalVolSurface floored(m.process->blackVolatility(), m.process->riskFreeRate(),
                              m.process->dividendYield(), m.process->stateVariable(), 1.0e-7,
                              floor);
    floored.enableExtrapolation();
    BOOST_CHECK_EQUAL(floored.localVol(saturday, 1.085, true), floor);
}

BOOST_AUTO_TEST_CASE(testFxLocalVolSurfaceArbitrage) {
    BOOST_TEST_MESSAGE("Testing that Dupire local vol fails on arbitrage, saying so...");

    const Date today(2, January, 2024);
    Settings::instance().evaluationDate() = today;
    const DayCounter dc = Actual365Fixed();
    const Handle<YieldTermStructure> rates(ext::make_shared<FlatForward>(today, 0.0, dc));
    const Handle<Quote> spot = makeQuoteHandle(1.0);

    // total variance falling between two expiries
    auto falling = ext::make_shared<BlackVarianceCurve>(
        today, std::vector<Date>{today + 90, today + 180},
        std::vector<Volatility>{0.20, 0.10}, dc, false);
    FxLocalVolSurface calendar(Handle<BlackVolTermStructure>(falling), rates, rates, spot);
    try {
        calendar.localVol(120.0 / 365.0, 1.0, true);
        BOOST_ERROR("no error on calendar arbitrage");
    } catch (Error& e) {
        BOOST_CHECK_MESSAGE(std::string(e.what()).find("calendar arbitrage") != std::string::npos,
                            "unexpected error: " << e.what());
    }

    // a smile too peaked to have a positive density
    Matrix vols(3, 2);
    vols[0][0] = vols[0][1] = 0.05;
    vols[1][0] = vols[1][1] = 0.60;
    vols[2][0] = vols[2][1] = 0.05;
    auto peaked = ext::make_shared<BlackVarianceSurface>(
        today, NullCalendar(), std::vector<Date>{today + 90, today + 180},
        std::vector<Real>{0.9, 1.0, 1.1}, vols, dc);
    FxLocalVolSurface butterfly(Handle<BlackVolTermStructure>(peaked), rates, rates, spot);
    try {
        butterfly.localVol(120.0 / 365.0, 1.0, true);
        BOOST_ERROR("no error on butterfly arbitrage");
    } catch (Error& e) {
        BOOST_CHECK_MESSAGE(std::string(e.what()).find("butterfly arbitrage") != std::string::npos,
                            "unexpected error: " << e.what());
    }
}

BOOST_AUTO_TEST_CASE(testFxVanillaBumpRiskLocalVolDefined) {
    BOOST_TEST_MESSAGE("Testing that the bump-risk local vol needs no substitute values...");

    FxMarket m;
    FxVanillaBumpRisk riskCalc(m.makeAtmCall(), m.pairMarket());
    std::vector<Time> times;
    std::vector<Real> strikes;
    for (Size i = 1; i <= 20; ++i)
        times.push_back(0.25 * i / 20.0);
    for (Size j = 0; j < 15; ++j)
        strikes.push_back(1.00 + 0.012 * j);
    std::ostringstream out;
    riskCalc.printLocalVolComparison(times, strikes, out);
    BOOST_CHECK_MESSAGE(out.str().find("defined on the whole grid") != std::string::npos,
                        "Dupire failed somewhere:\n" << out.str());
}

BOOST_AUTO_TEST_CASE(testLocalVolRepricesTheSmileFrom1To99Delta) {
    BOOST_TEST_MESSAGE("Testing that local vol reprices each smile model from 1 to 99 delta...");

    // EUR/USD on 2 January 2024: vanillas at 1 to 99 forward delta (at the
    // smile's own vol), priced with local vol by finite differences and
    // compared with Black on the smile, in vol bp.  Below 1 bp at every
    // point for SABR, SVI and the cost models with flat dynamics, although
    // the grid reaches far enough into the wings for Dupire to fail there
    // and use the fallback (thousands of times for SVI); the grid's own
    // error is a few tenths of a bp, and 200 spot points are needed at the
    // 1Y 1-delta strikes (100 give 2 bp).
    //
    // Item 49: the 1Y call wing of the sticky-delta cost smile reaches a
    // fold of the cost equation at about K = 1.51, where the smile is cut
    // and the total variance continues linearly.  Local vol jumps by a
    // third there, which slows the convergence of the 1-delta call a little
    // inside it (K = 1.43): 2.8 bp on this grid, 0.2 to 0.5 bp on 200x400
    // and 400x400.  Before the cut the smile followed the other root and
    // the price did not converge at all (from -1600 to +560 bp).  The
    // convex model's 1-delta call still diverges on grids with far more
    // spot than time points (100x700 and beyond), with finite local vols:
    // open.
    //
    // Scaled dynamics: its wings approach Lee's moment bound inside the
    // solved range, so there are bands of negative density where they meet
    // the linear wings; the 1Y deep puts are off (35 bp at 99 delta,
    // converged in the grid) and only warned.
    const Real deltas[] = {0.99, 0.95, 0.90, 0.75, 0.50, 0.25, 0.10, 0.05, 0.01};
    for (FxSmileModel model :
         {FxSmileModel::Sabr, FxSmileModel::Svi, FxSmileModel::CostFlatDynamics,
          FxSmileModel::CostScaledDynamics, FxSmileModel::CostStickyDelta,
          FxSmileModel::CostStickyDeltaConvex}) {
        const FxPairMarket market = eurusdJan2024(FxVolSurfaceConfig(model)).market;
        const auto black = market.blackProcess();
        // a pillar, between pillars, and the longest
        for (const Period& tenor : {1 * Months, 4 * Months, 1 * Years}) {
            const Date expiry =
                market.conventions().settlement().calendar().advance(market.asOf(), tenor);
            const DiscountFactor Bd = black->riskFreeRate()->discount(expiry);
            const Real F = market.spot() * black->dividendYield()->discount(expiry) / Bd;
            auto stdDev = [&](Real k) {
                return std::sqrt(market.volSurface()->blackVariance(expiry, k, true));
            };
            const auto process =
                market.localVolProcess(market.volSurface()->blackVol(expiry, F, true));
            for (Real delta : deltas) {
                // the strike of the forward delta: d1 = N^-1(delta) at its own vol
                const Real d1 = InverseCumulativeNormal()(delta);
                Real K = F;
                for (Size n = 0; n < 200; ++n) {
                    const Real s = stdDev(K);
                    K = F * std::exp(-s * d1 + 0.5 * s * s);
                }
                const Option::Type type = delta > 0.5 ? Option::Put : Option::Call;
                const Real s = stdDev(K);
                VanillaOption option(ext::make_shared<PlainVanillaPayoff>(type, K),
                                     ext::make_shared<EuropeanExercise>(expiry));
                option.setPricingEngine(
                    ext::make_shared<FxFdBlackScholesVanillaEngine>(process, 50, 200));
                const Real vega = blackFormulaStdDevDerivative(K, F, s, Bd) /
                                  std::sqrt(black->time(expiry));
                const Real errorBp = (option.NPV() - blackFormula(type, K, F, s, Bd)) / vega * 1e4;
                std::ostringstream point;
                point << model << ", " << tenor << ", "
                      << std::lround(100.0 * (type == Option::Put ? 1.0 - delta : delta))
                      << (type == Option::Put ? "-delta put" : "-delta call") << ": local vol off "
                      << errorBp << " bp";
                const bool stickyDelta = model == FxSmileModel::CostStickyDelta ||
                                         model == FxSmileModel::CostStickyDeltaConvex;
                if (model == FxSmileModel::CostScaledDynamics && tenor == 1 * Years &&
                    delta > 0.9) {
                    BOOST_WARN_MESSAGE(std::fabs(errorBp) < 1.0, point.str());
                    continue;
                }
                const Real tolerance = stickyDelta && tenor == 1 * Years && delta < 0.05 ? 4.0 : 1.0;
                BOOST_CHECK_MESSAGE(std::fabs(errorBp) < tolerance, point.str());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testTradingTimeFormsAgree) {
    BOOST_TEST_MESSAGE("Testing that trading time from dates and from times agree...");

    const Date today(5, January, 2024);  // a Friday
    Settings::instance().evaluationDate() = today;
    for (const Calendar& calendar : {Calendar(WeekendsOnly()), Calendar(TARGET())}) {
        for (Real w : {0.2, 0.3, 1.0}) {
            TradingTimeTermStructure ts(today, calendar, w);
            // every day for seven years, beyond any fixed holiday horizon
            for (Date d = today; d <= today + 7 * Years; ++d) {
                const Time byDate = ts.tradingTime(d);
                const Time byTime = ts.tradingTime(ts.timeFromReference(d));
                if (std::fabs(byDate - byTime) > 1.0e-14) {
                    BOOST_ERROR(calendar.name() << ", holiday weight " << w << ", " << d
                                                << ": " << byDate << " from the date, " << byTime
                                                << " from the time");
                    break;
                }
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testTradingTimeIsMonotonicAndContinuous) {
    BOOST_TEST_MESSAGE("Testing that trading time runs at rate 1 on business days and the holiday weight otherwise...");

    const Date today(5, January, 2024);
    Settings::instance().evaluationDate() = today;
    for (Real w : {0.2, 0.3, 1.0}) {
        TradingTimeTermStructure ts(today, TARGET(), w);
        // in tenths of a day over two months, including weekends and New Year
        const Real step = 0.1 / 365.0;
        Time previous = ts.tradingTime(0.0);
        BOOST_CHECK_EQUAL(previous, 0.0);
        for (Size i = 1; i <= 600; ++i) {
            const Time t = i * step, tt = ts.tradingTime(t);
            const Real rate = (tt - previous) / step;
            if (rate < w - 1.0e-9 || rate > 1.0 + 1.0e-9) {
                BOOST_ERROR("holiday weight " << w << ": rate " << rate << " at "
                                              << t * 365.0 << " days");
                break;
            }
            previous = tt;
        }
        if (w == 1.0)
            BOOST_CHECK_SMALL(ts.tradingTime(3.0) - 3.0, 1.0e-14);
    }

    // with weekend days weighted 0.2, a week has 5.4 trading days whatever its first day
    TradingTimeTermStructure ts(today, WeekendsOnly(), 0.2);
    for (Integer start = 0; start < 7; ++start)
        BOOST_CHECK_SMALL(ts.tradingTime(today + start, today + start + 7) * 365.0 - 5.4, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testTradingTimeEventJumps) {
    BOOST_TEST_MESSAGE("Testing trading time jumps at events...");

    const Date today(5, January, 2024);  // a Friday
    Settings::instance().evaluationDate() = today;
    const Date eventDate(10, January, 2024);  // the next Wednesday
    const Real timeOfDay = 13.5 / 24.0;
    auto size = ext::make_shared<SimpleQuote>(2.0);
    TradingTimeTermStructure plain(today, WeekendsOnly(), 0.2);
    TradingTimeTermStructure ts(
        today, WeekendsOnly(), 0.2,
        {ext::make_shared<JumpTradingTimeEvent>(eventDate, timeOfDay, Handle<Quote>(size)),
         ext::make_shared<JumpTradingTimeEvent>(Date(4, January, 2024), 0.5,
                                                makeQuoteHandle(5.0))});

    // the jump before the reference date has happened; the other is at its time
    const Time te = (eventDate - today + timeOfDay) / 365.0;
    const auto intervals = ts.eventIntervals();
    BOOST_REQUIRE_EQUAL(intervals.size(), Size(1));
    BOOST_CHECK_SMALL(intervals[0].first - te, 1.0e-12);
    BOOST_CHECK_EQUAL(intervals[0].first, intervals[0].second);
    const Time justBefore = te - 1.0e-9, justAfter = te + 1.0e-9;
    BOOST_CHECK_SMALL(ts.tradingTime(justBefore) - plain.tradingTime(justBefore), 1.0e-15);
    BOOST_CHECK_SMALL(ts.tradingTime(justAfter) - plain.tradingTime(justAfter) - 2.0 / 365.0,
                      1.0e-15);
    // by date: not yet at the start of the event day, included the day after
    BOOST_CHECK_SMALL(ts.tradingTime(eventDate) - plain.tradingTime(eventDate), 1.0e-15);
    BOOST_CHECK_SMALL(ts.tradingTime(eventDate + 1) - plain.tradingTime(eventDate + 1) - 2.0 / 365.0,
                      1.0e-15);

    // the jump follows its quote, and the change is notified
    auto observed = ext::make_shared<TradingTimeTermStructure>(
        today, WeekendsOnly(), 0.2,
        std::vector<ext::shared_ptr<TradingTimeEvent>>{
            ext::make_shared<JumpTradingTimeEvent>(eventDate, timeOfDay, Handle<Quote>(size))});
    Flag flag;
    flag.registerWith(observed);
    size->setValue(3.0);
    BOOST_CHECK(flag.isUp());
    BOOST_CHECK_SMALL(observed->tradingTime(eventDate + 1) - plain.tradingTime(eventDate + 1) -
                          3.0 / 365.0, 1.0e-15);
    // a jump cannot take trading time away
    size->setValue(-1.0);
    BOOST_CHECK_THROW(observed->tradingTime(eventDate + 1), Error);
    size->setValue(1.0);
    BOOST_CHECK_NO_THROW(observed->tradingTime(eventDate + 1));
}

BOOST_AUTO_TEST_CASE(testTradingTimeEventsNeedExplicitTimes) {
    BOOST_TEST_MESSAGE("Testing that trading-time events need explicit times of day...");

    const Date eventDate(10, January, 2024);
    const Handle<Quote> w = makeQuoteHandle(1.0);
    // a jump: no time, or midnight, is not accepted
    BOOST_CHECK_THROW(JumpTradingTimeEvent(eventDate, w), Error);
    BOOST_CHECK_THROW(JumpTradingTimeEvent(eventDate, 0.0, w), Error);
    BOOST_CHECK_THROW(JumpTradingTimeEvent(eventDate, 1.0, w), Error);
    BOOST_CHECK_THROW(JumpTradingTimeEvent(eventDate, 0.5, Handle<Quote>()), Error);
    const JumpTradingTimeEvent jump(eventDate, 0.25, w);
    BOOST_CHECK_EQUAL(jump.start(), eventDate.serialNumber() + 0.25);
    BOOST_CHECK_EQUAL(jump.end(), jump.start());

    // a diffuse event: midnight given explicitly is fine, and it must end after it starts
    const DiffuseTradingTimeEvent wholeDay(eventDate, 0.0, eventDate + 1, 0.0, w);
    BOOST_CHECK_EQUAL(wholeDay.end() - wholeDay.start(), 1.0);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(eventDate, 0.5, eventDate, 0.5, w), Error);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(eventDate, 0.5, eventDate, 0.4, w), Error);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(eventDate, 1.0, eventDate + 1, 0.0, w), Error);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(eventDate, 0.0, eventDate, -0.1, w), Error);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(eventDate, 0.5, eventDate, 0.6, Handle<Quote>()),
                      Error);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(eventDate, eventDate + 1, w), Error);

    BOOST_CHECK_THROW(TradingTimeTermStructure(eventDate, WeekendsOnly(), 0.2,
                                               {ext::shared_ptr<TradingTimeEvent>()}),
                      Error);
#ifdef QL_HIGH_RESOLUTION_DATE
    // a date carrying a time gives it; giving it twice is ambiguous
    const Date at1330(10, January, 2024, 13, 30, 0), at1500(10, January, 2024, 15, 0, 0);
    const JumpTradingTimeEvent fromDate(at1330, w);
    BOOST_CHECK_SMALL(fromDate.start() - (eventDate.serialNumber() + 13.5 / 24.0), 1.0e-9);
    BOOST_CHECK_THROW(JumpTradingTimeEvent(at1330, 0.5, w), Error);
    BOOST_CHECK_THROW(JumpTradingTimeEvent(Date(10, January, 2024, 0, 0, 0), w), Error);
    const DiffuseTradingTimeEvent fromDates(at1330, at1500, w);
    BOOST_CHECK_SMALL(fromDates.end() - fromDates.start() - 1.5 / 24.0, 1.0e-9);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(at1500, at1330, w), Error);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(at1330, 0.5, eventDate + 1, 0.0, w), Error);
    BOOST_CHECK_THROW(DiffuseTradingTimeEvent(eventDate, at1500, w), Error);
#endif
}

BOOST_AUTO_TEST_CASE(testTradingTimeRateDecisionWithPressConference) {
    BOOST_TEST_MESSAGE("Testing trading time over a rate decision and its press conference...");

    const Date today(5, January, 2024);  // a Friday
    Settings::instance().evaluationDate() = today;
    const Date meeting(10, January, 2024);  // a Wednesday
    const Real decision = 14.0 / 24.0, pressStart = 14.5 / 24.0, pressEnd = 15.5 / 24.0;
    auto jumpWeight = ext::make_shared<SimpleQuote>(1.0);
    auto pressWeight = ext::make_shared<SimpleQuote>(0.5);
    TradingTimeTermStructure plain(today, WeekendsOnly(), 0.2);
    auto ts = ext::make_shared<TradingTimeTermStructure>(
        today, WeekendsOnly(), 0.2,
        std::vector<ext::shared_ptr<TradingTimeEvent>>{
            ext::make_shared<JumpTradingTimeEvent>(meeting, decision, Handle<Quote>(jumpWeight)),
            ext::make_shared<DiffuseTradingTimeEvent>(meeting, pressStart, meeting, pressEnd,
                                                      Handle<Quote>(pressWeight))});

    // extra trading days over the plain curve, at a time of the meeting day
    auto extra = [&](Real timeOfDay) {
        const Time t = (meeting - today + timeOfDay) / 365.0;
        return (ts->tradingTime(t) - plain.tradingTime(t)) * 365.0;
    };
    const Real eps = 1.0e-9;
    BOOST_CHECK_SMALL(extra(decision - eps), 1.0e-9);
    BOOST_CHECK_SMALL(extra(decision + eps) - 1.0, 1.0e-9);
    BOOST_CHECK_SMALL(extra(pressStart) - 1.0, 1.0e-9);
    BOOST_CHECK_SMALL(extra(15.0 / 24.0) - 1.25, 1.0e-9);
    BOOST_CHECK_SMALL(extra(pressEnd) - 1.5, 1.0e-9);
    BOOST_CHECK_SMALL(extra(20.0 / 24.0) - 1.5, 1.0e-9);
    BOOST_CHECK_SMALL((ts->tradingTime(meeting + 30) - plain.tradingTime(meeting + 30)) * 365.0 - 1.5,
                      1.0e-9);

    const auto intervals = ts->eventIntervals();
    BOOST_REQUIRE_EQUAL(intervals.size(), Size(2));
    BOOST_CHECK_SMALL(intervals[1].first * 365.0 - (meeting - today + pressStart), 1.0e-9);
    BOOST_CHECK_SMALL(intervals[1].second * 365.0 - (meeting - today + pressEnd), 1.0e-9);

    // the two forms agree with events present
    for (Date d = today; d <= today + 30; ++d)
        BOOST_CHECK_SMALL(ts->tradingTime(d) - ts->tradingTime(ts->timeFromReference(d)), 1.0e-14);

    // both weights follow their quotes, with notification
    Flag flag;
    flag.registerWith(ts);
    pressWeight->setValue(1.0);
    BOOST_CHECK(flag.isUp());
    BOOST_CHECK_SMALL(extra(15.0 / 24.0) - 1.5, 1.0e-9);
    flag.lower();
    jumpWeight->setValue(2.0);
    BOOST_CHECK(flag.isUp());
    BOOST_CHECK_SMALL(extra(15.0 / 24.0) - 2.5, 1.0e-9);
}

BOOST_AUTO_TEST_CASE(testTradingTimeDiffuseEvents) {
    BOOST_TEST_MESSAGE("Testing trading time with diffuse events over whole days...");

    const Date today(18, December, 2023);  // a Monday
    Settings::instance().evaluationDate() = today;
    const Date christmasEve(22, December, 2023), quietStart(25, December, 2023);
    auto halfDay = ext::make_shared<SimpleQuote>(-0.5);
    const Real w = 0.5;
    auto wholeDays = [](const Date& start, const Date& end, const Handle<Quote>& weight) {
        return ext::make_shared<DiffuseTradingTimeEvent>(start, 0.0, end, 0.0, weight);
    };
    TradingTimeTermStructure plain(today, WeekendsOnly(), w);
    TradingTimeTermStructure ts(
        today, WeekendsOnly(), w,
        {wholeDays(christmasEve, christmasEve + 1, Handle<Quote>(halfDay)),
         wholeDays(quietStart, quietStart + 7, makeQuoteHandle(-2.8))});
    auto days = [](const TradingTimeTermStructure& c, const Date& d1, const Date& d2) {
        return c.tradingTime(d1, d2) * 365.0;
    };

    // a half day counts half, through the day
    BOOST_CHECK_SMALL(days(ts, christmasEve, christmasEve + 1) - 0.5, 1.0e-9);
    BOOST_CHECK_SMALL(ts.tradingTime(ts.timeFromReference(christmasEve) + 0.5 / 365.0) -
                          ts.tradingTime(christmasEve) - 0.25 / 365.0, 1.0e-12);
    // a quiet week takes 0.4 days from each of its seven days
    BOOST_CHECK_SMALL(days(ts, quietStart, quietStart + 7) - (days(plain, quietStart, quietStart + 7) - 2.8),
                      1.0e-9);
    BOOST_CHECK_SMALL(days(ts, quietStart, quietStart + 1) - 0.6, 1.0e-9);
    // elsewhere nothing changes
    BOOST_CHECK_SMALL(days(ts, today, christmasEve) - days(plain, today, christmasEve), 1.0e-9);
    for (Date d = today; d <= today + 60; ++d)
        BOOST_CHECK_SMALL(ts.tradingTime(d) - ts.tradingTime(ts.timeFromReference(d)), 1.0e-14);

    // the weight follows its quote, and the change is notified
    auto observed = ext::make_shared<TradingTimeTermStructure>(
        today, WeekendsOnly(), w,
        std::vector<ext::shared_ptr<TradingTimeEvent>>{
            wholeDays(christmasEve, christmasEve + 1, Handle<Quote>(halfDay))});
    BOOST_CHECK_SMALL(days(*observed, christmasEve, christmasEve + 1) - 0.5, 1.0e-9);
    Flag flag;
    flag.registerWith(observed);
    halfDay->setValue(0.5);
    BOOST_CHECK(flag.isUp());
    BOOST_CHECK_SMALL(days(*observed, christmasEve, christmasEve + 1) - 1.5, 1.0e-9);
    // more than the day's own rate cannot be taken away, nor all of it:
    // trading time must always run
    halfDay->setValue(-1.5);
    BOOST_CHECK_THROW(observed->tradingTime(christmasEve + 1), Error);
    halfDay->setValue(-1.0);
    BOOST_CHECK_THROW(observed->tradingTime(christmasEve + 1), Error);
    halfDay->setValue(-0.9);
    BOOST_CHECK_SMALL(days(*observed, christmasEve, christmasEve + 1) - 0.1, 1.0e-9);
}

BOOST_AUTO_TEST_CASE(testTradingTimeNegativeWeightsNeedCover) {
    BOOST_TEST_MESSAGE("Testing that negative event weights need trading time to take from...");

    const Date today(5, January, 2024);  // a Friday
    Settings::instance().evaluationDate() = today;
    const Date saturday(6, January, 2024);
    const auto negative = ext::make_shared<DiffuseTradingTimeEvent>(
        saturday, 10.0 / 24.0, saturday, 12.0 / 24.0, makeQuoteHandle(-0.05));
    // alone, it would take 0.6 days per day from a weekend running at 0.2,
    // and run trading time backwards
    TradingTimeTermStructure alone(today, WeekendsOnly(), 0.2, {negative});
    BOOST_CHECK_THROW(alone.tradingTime(today + 7), Error);
    // overlapped by an event giving enough for trading time to keep running, it is accepted
    const auto cover = ext::make_shared<DiffuseTradingTimeEvent>(
        saturday, 9.0 / 24.0, saturday, 13.0 / 24.0, makeQuoteHandle(0.1));
    TradingTimeTermStructure covered(today, WeekendsOnly(), 0.2, {negative, cover});
    BOOST_CHECK_SMALL(covered.tradingTime(today + 7) * 365.0 - 5.45, 1.0e-9);
    // a cover that is too small, or misses part of it, is not enough
    TradingTimeTermStructure tooSmall(
        today, WeekendsOnly(), 0.2,
        {negative, ext::make_shared<DiffuseTradingTimeEvent>(saturday, 9.0 / 24.0, saturday,
                                                             13.0 / 24.0, makeQuoteHandle(0.06))});
    BOOST_CHECK_THROW(tooSmall.tradingTime(today + 7), Error);
    TradingTimeTermStructure partial(
        today, WeekendsOnly(), 0.2,
        {negative, ext::make_shared<DiffuseTradingTimeEvent>(saturday, 11.0 / 24.0, saturday,
                                                             13.0 / 24.0, makeQuoteHandle(1.0))});
    BOOST_CHECK_THROW(partial.tradingTime(today + 7), Error);
    // a negative event already over by the reference date is not checked
    TradingTimeTermStructure past(saturday + 1, WeekendsOnly(), 0.2, {negative});
    BOOST_CHECK_NO_THROW(past.tradingTime(saturday + 8));
}

BOOST_AUTO_TEST_CASE(testTradingTimeEventInProgress) {
    BOOST_TEST_MESSAGE("Testing trading time with an event in progress at the reference date...");

    const Date today(10, January, 2024);  // a Wednesday
    Settings::instance().evaluationDate() = today;
    // released evenly from yesterday to tomorrow, so half of it by today
    TradingTimeTermStructure plain(today, WeekendsOnly(), 0.2);
    TradingTimeTermStructure ts(today, WeekendsOnly(), 0.2,
                                {ext::make_shared<DiffuseTradingTimeEvent>(
                                    today - 1, 0.0, today + 1, 0.0, makeQuoteHandle(1.0))});
    BOOST_CHECK_SMALL((ts.tradingTime(today + 1) - plain.tradingTime(today + 1)) * 365.0 - 0.5,
                      1.0e-9);
    BOOST_CHECK_SMALL((ts.tradingTime(0.5 / 365.0) - plain.tradingTime(0.5 / 365.0)) * 365.0 - 0.25,
                      1.0e-9);
    const auto intervals = ts.eventIntervals();
    BOOST_REQUIRE_EQUAL(intervals.size(), Size(1));
    BOOST_CHECK_EQUAL(intervals[0].first, 0.0);
    BOOST_CHECK_SMALL(intervals[0].second * 365.0 - 1.0, 1.0e-9);

    // once over, it is gone
    TradingTimeTermStructure later(today + 1, WeekendsOnly(), 0.2, ts.events());
    BOOST_CHECK(later.eventIntervals().empty());
}

#ifdef QL_HIGH_RESOLUTION_DATE
BOOST_AUTO_TEST_CASE(testTradingTimeIntradayReference) {
    BOOST_TEST_MESSAGE("Testing trading time from a reference date carrying a time of day...");

    const Date day(10, January, 2024);  // a Wednesday
    const Date now(10, January, 2024, 14, 0, 0);
    const std::vector<ext::shared_ptr<TradingTimeEvent>> events = {
        ext::make_shared<JumpTradingTimeEvent>(day, 10.0 / 24.0, makeQuoteHandle(1.0)),
        ext::make_shared<JumpTradingTimeEvent>(day, 16.0 / 24.0, makeQuoteHandle(2.0)),
        ext::make_shared<DiffuseTradingTimeEvent>(day, 13.0 / 24.0, day, 15.0 / 24.0,
                                                  makeQuoteHandle(4.0))};

    Settings::instance().evaluationDate() = now;
    TradingTimeTermStructure fixed(now, WeekendsOnly(), 0.2, events);
    TradingTimeTermStructure floating(WeekendsOnly(), 0.2, events);
    TradingTimeTermStructure fromDay(day, WeekendsOnly(), 0.2, events);
    for (const TradingTimeTermStructure* ts : {&fixed, &floating}) {
        BOOST_CHECK_EQUAL(ts->referenceDate(), now);
        // the 10:00 jump has happened; half the diffuse event is left, and the 16:00 jump
        BOOST_CHECK_EQUAL(ts->eventIntervals().size(), Size(2));
        BOOST_CHECK_SMALL(ts->tradingTime(day + 1) * 365.0 - (10.0 / 24.0 + 2.0 + 2.0), 1.0e-9);
        BOOST_CHECK_SMALL(ts->tradingTime(1.0 / 24.0 / 365.0) * 365.0 - (1.0 / 24.0 + 2.0),
                          1.0e-9);
        BOOST_CHECK_SMALL(ts->tradingTime(Date(10, January, 2024, 16, 0, 1)) * 365.0 -
                              (2.0 / 24.0 + 1.0 / 86400.0 + 2.0 + 2.0), 1.0e-9);
        BOOST_CHECK_THROW(ts->tradingTime(Date(10, January, 2024, 13, 0, 0)), Error);
    }
    // from the start of the day, everything counts
    BOOST_CHECK_SMALL(fromDay.tradingTime(day + 1) * 365.0 - (1.0 + 1.0 + 2.0 + 4.0), 1.0e-9);
    // and the times agree with the day-based curve
    BOOST_CHECK_SMALL(fromDay.tradingTime(now, day + 1) - fixed.tradingTime(day + 1), 1.0e-12);

    // the floating curve follows the time of day too
    Settings::instance().evaluationDate() = Date(10, January, 2024, 9, 0, 0);
    BOOST_CHECK_EQUAL(floating.eventIntervals().size(), Size(3));
    BOOST_CHECK_SMALL(floating.tradingTime(day + 1) * 365.0 - (15.0 / 24.0 + 1.0 + 2.0 + 4.0),
                      1.0e-9);
}
#endif

BOOST_AUTO_TEST_CASE(testTradingTimeFloatingReference) {
    BOOST_TEST_MESSAGE("Testing trading time with a reference date following the evaluation date...");

    const Date today(5, January, 2024);
    Settings::instance().evaluationDate() = today;
    TradingTimeTermStructure floating(TARGET(), 0.2);
    floating.tradingTime(today + 30);  // build the state for the first reference date
    for (Integer days : {1, 7, 400}) {
        // the reference date is the evaluation date, even on a weekend:
        // trading time runs from now
        Settings::instance().evaluationDate() = today + days;
        const Date reference = floating.referenceDate();
        BOOST_CHECK_EQUAL(reference, today + days);
        TradingTimeTermStructure fixed(reference, TARGET(), 0.2);
        for (Integer ahead : {1, 30, 365}) {
            BOOST_CHECK_SMALL(floating.tradingTime(reference + ahead) -
                                  fixed.tradingTime(reference + ahead), 1.0e-15);
            BOOST_CHECK_SMALL(floating.tradingTime(ahead / 365.0) - fixed.tradingTime(ahead / 365.0),
                              1.0e-15);
        }
    }
}

BOOST_AUTO_TEST_CASE(testTradingTimeEdgeCasesAndValidation) {
    BOOST_TEST_MESSAGE("Testing trading time edge cases and input validation...");

    const Date saturday(6, January, 2024);
    Settings::instance().evaluationDate() = saturday;
    TradingTimeTermStructure ts(saturday, WeekendsOnly(), 0.25);
    BOOST_CHECK_EQUAL(ts.tradingTime(saturday, saturday), 0.0);
    // starting on a weekend, time runs at the holiday weight
    BOOST_CHECK_SMALL(ts.tradingTime(0.5 / 365.0) * 365.0 - 0.125, 1.0e-12);
    BOOST_CHECK_SMALL(ts.tradingTime(saturday + 3, saturday + 1) + ts.tradingTime(saturday + 1, saturday + 3),
                      1.0e-15);
    BOOST_CHECK_THROW(ts.tradingTime(saturday - 1), Error);
    BOOST_CHECK_THROW(ts.tradingTime(-1.0 / 365.0), Error);

    BOOST_CHECK_THROW(TradingTimeTermStructure(saturday, WeekendsOnly(), -0.1), Error);
    BOOST_CHECK_THROW(TradingTimeTermStructure(saturday, WeekendsOnly(), 1.1), Error);
    // default construction: reference date at the evaluation date, even on a weekend
    TradingTimeTermStructure byDefault;
    BOOST_CHECK_EQUAL(byDefault.referenceDate(), saturday);
}

// ─────────────────────────────────────────────────────────────────────────────
//  P&L explain: tenor expiries, event variance, roll and explain
// ─────────────────────────────────────────────────────────────────────────────

namespace {

    struct ExplainMarket {
        std::vector<Period> tenors = {1 * Weeks, 1 * Months, 3 * Months, 6 * Months, 1 * Years};
        FxPairConventions conventions{"EUR",
                                      "USD",
                                      FxSettleConvention(WeekendsOnly(), 2),
                                      FxExpiryCut(10),
                                      DeltaVolQuote::Fwd,
                                      DeltaVolQuote::AtmDeltaNeutral,
                                      FxRrBfQuotes::SmileStrangle};
        FxVolSurfaceConfig config{FxSmileModel::Sabr, FxVolInterpolation::Ncp, 0.2};
        Date today = Date(2, January, 2024);  // a Tuesday

        static Handle<YieldTermStructure> curve(const Date& d, Rate r) {
            return Handle<YieldTermStructure>(
                ext::make_shared<FlatForward>(d, r, Actual365Fixed()));
        }

        static FxVolQuotes quotes() {
            return FxVolQuotes({1 * Weeks, 1 * Months, 3 * Months, 6 * Months, 1 * Years},
                               {0.25, 0.10}, {0.0800, 0.0820, 0.0850, 0.0900, 0.0930},
                               {{-0.010, -0.020}, {-0.012, -0.024}, {-0.014, -0.028},
                                {-0.016, -0.031}, {-0.017, -0.033}},
                               {{0.0035, 0.0075}, {0.0040, 0.0085}, {0.0045, 0.0095},
                                {0.0050, 0.0105}, {0.0055, 0.0115}});
        }

        FxPairMarket market(const Date& date, Real spot, Rate rFor, Rate rDom) const {
            return FxPairMarket(date, conventions, spot, curve(date, rFor), curve(date, rDom),
                                quotes(), {}, config);
        }
        FxPairMarket market() const { return market(today, 1.0850, 0.04, 0.0525); }
    };

    Real explainedSum(const FxPnlExplainResult& r) {
        return r.theta + r.volRollAtm + r.volRollRiskReversal + r.volRollButterfly +
               r.volRollOther + r.delta + r.gamma + r.spotSmileVega + r.spotSmileVanna +
               r.vegaAtm + r.vegaRiskReversal + r.vegaButterfly + r.vannaAtm +
               r.vannaRiskReversal + r.vannaButterfly + r.volga;
    }

    void printExplain(const std::string& name, const FxPnlExplainResult& r) {
        BOOST_TEST_MESSAGE(name << ": total " << r.total << " theta " << r.theta << " roll ["
                                << r.volRollAtm << ", " << r.volRollRiskReversal << ", "
                                << r.volRollButterfly << ", " << r.volRollOther << "] delta "
                                << r.delta << " gamma " << r.gamma << " spotSmile ["
                                << r.spotSmileVega << ", " << r.spotSmileVanna << "] vega ["
                                << r.vegaAtm << ", " << r.vegaRiskReversal << ", "
                                << r.vegaButterfly << "] vanna [" << r.vannaAtm << ", "
                                << r.vannaRiskReversal << ", " << r.vannaButterfly << "] volga "
                                << r.volga << " residual " << r.residual << " vols ["
                                << r.volToday << ", " << r.volRolled << ", " << r.volNext << "]");
    }

}

BOOST_AUTO_TEST_CASE(testTradingTimeCalendarTimeIsItsInverse) {
    BOOST_TEST_MESSAGE("Testing that calendar time inverts trading time...");

    const Date today(2, January, 2024);
    Settings::instance().evaluationDate() = today;
    const Date eventDate(10, January, 2024);
    const Real eventTime = 13.5 / 24.0, eventWeight = 2.0;
    TradingTimeTermStructure ts(today, TARGET(), 0.2,
                                {ext::make_shared<JumpTradingTimeEvent>(
                                    eventDate, eventTime, makeQuoteHandle(eventWeight))});

    // trading time at calendar times, in tenths of a day over a month, maps back
    for (Size i = 0; i <= 300; ++i) {
        const Time t = i * 0.1 / 365.0;
        BOOST_CHECK_SMALL(ts.calendarTime(ts.tradingTime(t)) - t, 1.0e-11);
    }
    // calendar time at trading times maps back, except within the jump
    const Time te = (eventDate - today + eventTime) / 365.0;
    const Time tauBefore = ts.tradingTime(te - 1.0e-9), tauAfter = ts.tradingTime(te);
    // the base trading time just before the event takes 1e-9 years too
    BOOST_CHECK_SMALL((tauAfter - tauBefore) * 365.0 - eventWeight, 1.0e-6);
    for (Size i = 0; i <= 300; ++i) {
        const Time tau = i * 0.1 / 365.0;
        const Time t = ts.calendarTime(tau);
        if (tau > tauBefore && tau < tauAfter)
            BOOST_CHECK_SMALL(t - te, 1.0e-11);  // the jump's trading time passes at its instant
        else
            BOOST_CHECK_SMALL(ts.tradingTime(t) - tau, 1.0e-11);
    }

    // trading time standing still would have no unique inverse: holidays
    // need a positive weight
    BOOST_CHECK_THROW(TradingTimeTermStructure(today, TARGET(), 0.0), Error);
}

BOOST_AUTO_TEST_CASE(testTradingTimeDayCounterAndCurve) {
    BOOST_TEST_MESSAGE("Testing curves on the trading-time clock...");

    FxMarket m(0.2);
    const TradingTimeDayCounter dc(m.timeTs);
    const Handle<YieldTermStructure> curve(
        ext::make_shared<TradingTimeYieldTermStructure>(m.domesticTs, m.timeTs));
    for (Integer d : {1, 4, 5, 6, 30, 91, 400}) {
        const Date date = m.today + d;
        // year fractions are trading times...
        BOOST_CHECK_SMALL(dc.yearFraction(m.today, date) - m.timeTs->tradingTime(date), 1.0e-15);
        BOOST_CHECK_SMALL(curve->timeFromReference(date) - m.timeTs->tradingTime(date), 1.0e-15);
        // ...and discount factors at dates are unchanged
        BOOST_CHECK_CLOSE(curve->discount(date), m.domesticTs->discount(date), 1.0e-9);
    }
    // a weekend takes little trading time but its carry: the rate per year of
    // trading time is higher over it than over a business day
    const Date friday(5, January, 2024), monday(8, January, 2024), tuesday(9, January, 2024);
    const Rate weekend = curve->forwardRate(friday + 1, monday, dc, Continuous).rate();
    const Rate businessDay = curve->forwardRate(monday, tuesday, dc, Continuous).rate();
    BOOST_CHECK_CLOSE(weekend / businessDay, 2.0 / 0.4, 1.0e-6);

    // both reference dates must agree
    const Handle<TradingTimeTermStructure> later(
        ext::make_shared<TradingTimeTermStructure>(m.today + 1, WeekendsOnly(), 0.2));
    BOOST_CHECK_THROW(TradingTimeYieldTermStructure(m.domesticTs, later), Error);
}

BOOST_AUTO_TEST_CASE(testTimeAxesCompareClocks) {
    BOOST_TEST_MESSAGE("Testing that time axes compare the trading-time clocks...");

    FxMarket m;
    const FxPairMarket market = m.pairMarket();
    const Handle<TradingTimeTermStructure> clock = market.tradingTime();
    // a second clock built alike: day counters compare equal by name
    const Handle<TradingTimeTermStructure> twin(ext::make_shared<TradingTimeTermStructure>(
        clock->referenceDate(), WeekendsOnly(), clock->holidayWeight()));
    const DayCounter onClock = TradingTimeDayCounter(clock);
    const DayCounter onTwin = TradingTimeDayCounter(twin);
    BOOST_CHECK(onClock == onTwin);
    BOOST_CHECK(!onSameTimeAxis(onClock, onTwin));
    BOOST_CHECK(onSameTimeAxis(onClock, TradingTimeDayCounter(clock)));
    BOOST_CHECK(onSameTimeAxis(onClock, market.tradingTimeDomesticCurve()->dayCounter()));
    BOOST_CHECK(onSameTimeAxis(market.volSurface()->dayCounter(),
                               market.tradingTimeForeignCurve()->dayCounter()));
    // calendar-time day counters compare as before
    BOOST_CHECK(!onSameTimeAxis(onClock, Actual365Fixed()));
    BOOST_CHECK(!onSameTimeAxis(Actual365Fixed(), onClock));
    BOOST_CHECK(onSameTimeAxis(Actual360(), Actual360()));
    BOOST_CHECK(!onSameTimeAxis(Actual360(), Actual365Fixed()));
    // a relinked clock is read on its new link
    RelinkableHandle<TradingTimeTermStructure> relinkable(clock.currentLink());
    const DayCounter onRelinkable = TradingTimeDayCounter(relinkable);
    BOOST_CHECK(onSameTimeAxis(onRelinkable, onClock));
    relinkable.linkTo(twin.currentLink());
    BOOST_CHECK(onSameTimeAxis(onRelinkable, onTwin));
    BOOST_CHECK(!onSameTimeAxis(onRelinkable, onClock));

    // local vol needs the curves on the surface's own clock, not a twin
    const Handle<YieldTermStructure> foreignOnTwin(
        ext::make_shared<TradingTimeYieldTermStructure>(market.foreignCurve(), twin));
    const Handle<YieldTermStructure> domesticOnTwin(
        ext::make_shared<TradingTimeYieldTermStructure>(market.domesticCurve(), twin));
    const Handle<BlackVolTermStructure> surface(market.volSurface());
    BOOST_CHECK_THROW(makeFxLocalVolProcess(market.spotQuote(), foreignOnTwin, domesticOnTwin,
                                            market.conventions().settlement(), surface),
                      Error);
    BOOST_CHECK_NO_THROW(makeFxLocalVolProcess(
        market.spotQuote(), market.tradingTimeForeignCurve(), market.tradingTimeDomesticCurve(),
        market.conventions().settlement(), surface));
}

BOOST_AUTO_TEST_CASE(testValuationTimeReleasesEvents) {
    BOOST_TEST_MESSAGE("Testing FX events against the valuation time of day...");

    const Date today(2, January, 2024);
    const Real v = 1.0e-4;
    // today at 08:30 and 14:00 New York, tomorrow at noon
    const std::vector<FxVolEvent> events = {
        {today, 8.5 / 24.0, v}, {today, 14.0 / 24.0, 2.0 * v}, {today + 1, 0.5, 4.0 * v}};
    auto variance = [&](Real valuationTime) {
        Real total = 0.0;
        for (const auto& e : fxPendingEvents(events, today, valuationTime))
            total += e.variance;
        return total;
    };
    BOOST_CHECK_CLOSE(variance(1.0), 4.0 * v, 1.0e-12);         // end of day: tomorrow's
    BOOST_CHECK_CLOSE(variance(9.0 / 24.0), 6.0 * v, 1.0e-12);  // 09:00: and 14:00
    BOOST_CHECK_CLOSE(variance(7.0 / 24.0), 7.0 * v, 1.0e-12);  // 07:00: all three
    BOOST_CHECK_CLOSE(variance(14.0 / 24.0), 4.0 * v, 1.0e-12); // at an event: released
    BOOST_CHECK_THROW(fxPendingEvents(events, today, 0.0), Error);
    BOOST_CHECK_THROW(fxPendingEvents(events, today, 1.5), Error);
    // an option expiring tomorrow at the 10:00 cut sees today's pending
    // events, but not tomorrow's noon one
    const FxExpiryCut cut(10);
    BOOST_CHECK_CLOSE(fxEventVariance(events, today, today + 1, cut, 7.0 / 24.0), 3.0 * v,
                      1.0e-12);
    BOOST_CHECK_EQUAL(fxEventVariance(events, today, today + 1, cut), 0.0);

    // on the surface: the quotes hold whatever the time, so the pillars
    // reprice them, and an expiry before the first pillar sees the pending
    // events of today, those before the cut included
    FxMarket m;
    const FxPairMarket endOfDay = m.pairMarket().withEvents(events);
    BOOST_CHECK_EQUAL(endOfDay.valuationTime(), 1.0);
    BOOST_CHECK_THROW(endOfDay.withValuationTime(0.0), Error);
    const Date tomorrow = today + 1;
    const Real k = endOfDay.forward(tomorrow);
    auto totalVariance = [&](const FxPairMarket& market, const Date& expiry, Real strike) {
        const Real vol = market.marketVol(expiry, strike);
        return vol * vol * Actual365Fixed().yearFraction(today, expiry);
    };
    for (Real time : {9.0 / 24.0, 7.0 / 24.0}) {
        const FxPairMarket early = endOfDay.withValuationTime(time);
        BOOST_CHECK_EQUAL(early.valuationTime(), time);
        const Real pending = fxEventVariance(events, today, tomorrow, cut, time);
        // the base rate is net of the events, so the extra variance is a
        // little less than theirs: by their share of trading time to 3M
        const Real extra =
            totalVariance(early, tomorrow, k) - totalVariance(endOfDay, tomorrow, k);
        BOOST_TEST_MESSAGE("  valuation at " << time * 24.0 << "h: extra variance " << extra
                                              << ", pending events " << pending);
        BOOST_CHECK_MESSAGE(extra > 0.97 * pending && extra < pending,
                            "valuation at " << time * 24.0 << "h: extra variance " << extra
                                            << " against pending events " << pending);
        const Real atm3M = early.expiryQuotes(m.expiry3M).atm;
        BOOST_CHECK_CLOSE(atm3M, endOfDay.expiryQuotes(m.expiry3M).atm, 1.0e-6);
        // rolling keeps the time of day
        BOOST_CHECK_EQUAL(early.rolled(tomorrow).valuationTime(), time);
    }
}

BOOST_AUTO_TEST_CASE(testVarianceToOtherCuts) {
    BOOST_TEST_MESSAGE("Testing FX variances to cuts other than the surface's...");

    FxMarket m;
    const FxPairMarket plain = m.pairMarket();
    const FxExpiryCut newYork = plain.conventions().cut();
    BOOST_REQUIRE_CLOSE(newYork.timeOfDay(), 10.0 / 24.0, 1.0e-12);
    const FxExpiryCut tokyo(1), late(15);  // 15:00 Tokyo is about 01:00 New York
    // an event at noon New York on the expiry date of a one-month option
    const Date expiry(1, February, 2024);
    const Real v = 1.0e-4;
    const FxPairMarket withEvent = plain.withEvents({{expiry, 0.5, v}});

    for (const FxPairMarket& market : {plain, withEvent}) {
        const auto surface = market.volSurface();
        for (Real moneyness : {0.95, 1.0, 1.05}) {
            const Real k = moneyness * market.forward(expiry);
            // at the surface's own cut, the date's variance
            BOOST_CHECK_CLOSE(surface->varianceToCut(expiry, k, newYork),
                              surface->blackVariance(expiry, k), 1.0e-9);
            BOOST_CHECK_CLOSE(market.marketVol(expiry, k, newYork), market.marketVol(expiry, k),
                              1.0e-9);
            // a later cut, a later instant; an earlier one, an earlier
            BOOST_CHECK(surface->varianceToCut(expiry, k, late) >
                        surface->varianceToCut(expiry, k, newYork));
            BOOST_CHECK(surface->varianceToCut(expiry, k, tokyo) <
                        surface->varianceToCut(expiry, k, newYork));
        }
        BOOST_CHECK(surface->expiryTime(expiry, tokyo) < surface->expiryTime(expiry, newYork));
    }
    // the event comes between the New York and the late cut: only the late
    // one sees it, net of the base variance the cuts are apart without it
    const Real k = withEvent.forward(expiry);
    auto spread = [&](const FxPairMarket& market, const FxExpiryCut& a, const FxExpiryCut& b) {
        return market.volSurface()->varianceToCut(expiry, k, a) -
               market.volSurface()->varianceToCut(expiry, k, b);
    };
    BOOST_TEST_MESSAGE("  15:00 less 10:00: " << spread(withEvent, late, newYork)
                                             << " with the event, "
                                             << spread(plain, late, newYork) << " without");
    BOOST_TEST_MESSAGE("  10:00 less 01:00: " << spread(withEvent, newYork, tokyo)
                                             << " with the event, "
                                             << spread(plain, newYork, tokyo) << " without");
    BOOST_CHECK_CLOSE(spread(withEvent, late, newYork) - spread(plain, late, newYork), v, 2.0);
    BOOST_CHECK_SMALL(spread(withEvent, newYork, tokyo) - spread(plain, newYork, tokyo), 0.02 * v);
    // a cut before the reference instant cannot be priced
    BOOST_CHECK_THROW(withEvent.volSurface()->expiryTime(m.today, tokyo), Error);
    BOOST_CHECK_NO_THROW(withEvent.volSurface()->expiryTime(m.today, late));
}

BOOST_AUTO_TEST_CASE(testFxPairMarketTradingTimePreservesPrices) {
    BOOST_TEST_MESSAGE("Testing that a pair market on the trading-time clock prices as in "
                       "calendar time...");

    // with an event, released in the middle of a trading day
    FxMarket m(0.2);
    const FxPairMarket market =
        m.pairMarket().withEvents({{Date(31, January, 2024), 0.8, 1.5e-5}});
    const auto tradingProcess = market.blackProcess();
    const auto localVolProcess = market.localVolProcess();

    for (const Date& expiry : {Date(9, January, 2024), Date(1, February, 2024), m.expiry3M,
                               Date(2, May, 2024)}) {
        const Real fwd = market.forward(expiry);
        for (Real moneyness : {0.95, 1.0, 1.05}) {
            VanillaOption option(
                ext::make_shared<PlainVanillaPayoff>(Option::Call, moneyness * fwd),
                ext::make_shared<EuropeanExercise>(expiry));
            // a change of clock leaves Black prices unchanged: those at the
            // quote-convention vols, per year of calendar time...
            // (on the settlement forward, discounted from the expiry, as
            // the engine does)
            const Real calendarPrice = blackFormula(
                Option::Call, moneyness * fwd, fwd,
                market.marketVol(expiry, moneyness * fwd) *
                    std::sqrt(Actual365Fixed().yearFraction(market.asOf(), expiry)),
                market.domesticCurve()->discount(expiry));
            option.setPricingEngine(ext::make_shared<AnalyticEuropeanEngine>(tradingProcess));
            BOOST_CHECK_CLOSE(option.NPV(), calendarPrice, 1.0e-8);
            // ...and local vol in trading time reprices them
            option.setPricingEngine(
                ext::make_shared<FxFdBlackScholesVanillaEngine>(localVolProcess, 200, 200));
            // to 0.5%, or a millionth of the forward far out of the money
            const Real tolerance = std::max(0.005 * calendarPrice, 1.0e-6 * fwd);
            if (std::fabs(option.NPV() - calendarPrice) > tolerance)
                BOOST_ERROR("local vol in trading time misprices " << expiry << " at "
                            << moneyness << " F: " << option.NPV() << " against Black "
                            << calendarPrice);
        }
    }

    // local vol in trading time does not drop over a weekend, as it would
    // in calendar time
    const Real s = market.spot();
    const Date friday(5, January, 2024), sunday(7, January, 2024);
    const auto& tradingLocalVol = localVolProcess->localVolatility();
    const Real tradingRatio =
        tradingLocalVol->localVol(sunday, s, true) / tradingLocalVol->localVol(friday, s, true);
    BOOST_CHECK_SMALL(tradingRatio - 1.0, 0.2);
}

BOOST_AUTO_TEST_CASE(testFxTenorExpiryDates) {
    BOOST_TEST_MESSAGE("Testing FX tenor expiry and delivery dates...");

    const FxSettleConvention settlement(WeekendsOnly(), 2);
    const Date trade(2, January, 2024);  // Tuesday, spot Thursday 4 January

    struct Case { Period tenor; Date expiry, delivery; };
    const std::vector<Case> cases = {
        {1 * Days, Date(3, January, 2024), Date(5, January, 2024)},
        {1 * Weeks, Date(9, January, 2024), Date(11, January, 2024)},
        // 4 February is a Sunday: delivery rolls to Monday 5 February
        {1 * Months, Date(1, February, 2024), Date(5, February, 2024)},
        {3 * Months, Date(2, April, 2024), Date(4, April, 2024)},
        {6 * Months, Date(2, July, 2024), Date(4, July, 2024)},
        {1 * Years, Date(2, January, 2025), Date(6, January, 2025)},
    };
    for (const auto& c : cases) {
        BOOST_CHECK_EQUAL(fxExpiryDate(trade, c.tenor, settlement), c.expiry);
        BOOST_CHECK_EQUAL(fxDeliveryDate(trade, c.tenor, settlement), c.delivery);
        BOOST_CHECK_EQUAL(settlement.valueDate(fxExpiryDate(trade, c.tenor, settlement)),
                          c.delivery);
    }

    // end of month: spot on Thursday 29 February, the last business day of
    // the month, delivers on the last business day of March (Friday 29th)
    const Date eom(27, February, 2024);
    BOOST_CHECK_EQUAL(fxDeliveryDate(eom, 1 * Months, settlement), Date(29, March, 2024));
    BOOST_CHECK_EQUAL(fxExpiryDate(eom, 1 * Months, settlement), Date(27, March, 2024));

    BOOST_CHECK_THROW(fxExpiryDate(trade, 0 * Days, settlement), Error);
}

BOOST_AUTO_TEST_CASE(testFxEventVarianceIsHeldConstant) {
    BOOST_TEST_MESSAGE("Testing that FX vol events release their own variance...");

    ExplainMarket data;
    const Date event(17, January, 2024);  // a Wednesday inside the 1M pillar interval
    const Real v = 2.0e-5;
    const FxPairMarket m = data.market().withEvents({{event, 0.5, v}});

    // ATM variance released over the event's day, less that of an ordinary
    // business day in the same pillar interval, is the event's variance
    auto eventJump = [&](const FxPairMarket& market) {
        const FxVarianceSurface& s = *market.volSurface();
        const Real withEvent = s.atmVar(event + 1) - s.atmVar(event);
        const Real ordinary = s.atmVar(event) - s.atmVar(event - 1);
        return withEvent - ordinary;
    };
    BOOST_CHECK_CLOSE(eventJump(m), v, 1.0e-8);

    // bumping the ATMs moves the base vol but not the event's variance
    FxVolQuotes bumped = m.quotes();
    for (auto& a : bumped.atms)
        a += 0.01;
    BOOST_CHECK_CLOSE(eventJump(m.withQuotes(bumped)), v, 1.0e-8);

    // the event only redistributes variance within the pillar interval: the
    // pillars' (fitted) ATM vols are those of the surface without the event
    const FxPairMarket noEvent = m.withEvents({});
    const FxVarianceSurface& s = *m.volSurface();
    const FxVarianceSurface& s0 = *noEvent.volSurface();
    for (const auto& pillar : m.pillars())
        BOOST_CHECK_CLOSE(s.atmVol(pillar), s0.atmVol(pillar), 1.0e-12);
    // before the event the ATM variance is lower than without it, after it the same
    const Date oneMonth = m.pillars()[1];
    BOOST_CHECK_LT(s.atmVar(event), s0.atmVar(event));
    BOOST_CHECK_CLOSE(s.atmVar(oneMonth), s0.atmVar(oneMonth), 1.0e-12);

    // the event's variance cannot exceed the pillar's forward variance
    BOOST_CHECK_THROW(m.withEvents({{event, 0.5, 1.0e-3}}).volSurface(), Error);
}

BOOST_AUTO_TEST_CASE(testFxEventsOnExpiryDateFollowTheCut) {
    BOOST_TEST_MESSAGE("Testing that an expiry sees the events of its date before its cut...");

    ExplainMarket data;
    const FxExpiryCut& cut = data.conventions.cut();  // New York 10:00
    const Date wednesday(17, January, 2024);
    const Real morning = 8.5 / 24.0, afternoon = 14.0 / 24.0;

    // the release before the cut counts for the day's expiry, the one at the
    // cut and the one after it only for later expiries
    const std::vector<FxVolEvent> events = {
        {wednesday, morning, 1.0e-5},
        {wednesday, 10.0 / 24.0, 2.0e-5},
        {wednesday, afternoon, 4.0e-5}};
    BOOST_CHECK_CLOSE(fxEventVariance(events, data.today, wednesday, cut), 1.0e-5, 1.0e-12);
    BOOST_CHECK_CLOSE(fxEventVariance(events, data.today, wednesday + 1, cut), 7.0e-5, 1.0e-12);
    // a Tokyo 15:00 cut is 01:00 in New York: the morning release comes after it
    BOOST_CHECK_EQUAL(fxEventVariance(events, data.today, wednesday, FxExpiryCut(1)), 0.0);
    // times of day computed differently are the same instant
    BOOST_CHECK(!fxEventPrecedesExpiry({wednesday, 600.0 / 1440.0, 1.0}, wednesday, cut));
    BOOST_CHECK(!fxEventPrecedesExpiry({wednesday, 10.0 / 24.0 - 1.0e-12, 1.0}, wednesday, cut));
    BOOST_CHECK(fxEventPrecedesExpiry({wednesday - 1, afternoon, 1.0}, wednesday, cut));

    // on the surface: ATM variance released by an expiry over the day
    // before, less that of the ordinary business day before it
    auto jump = [&](const std::vector<FxVolEvent>& evs, const Date& day) {
        const FxPairMarket m = data.market().withEvents(evs);
        const FxVarianceSurface& s = *m.volSurface();
        return (s.atmVar(day) - s.atmVar(day - 1)) - (s.atmVar(day - 1) - s.atmVar(day - 2));
    };
    const Real v = 2.0e-5;
    // the Wednesday expiry sees the morning event...
    BOOST_CHECK_CLOSE(jump({{wednesday, morning, v}}, wednesday), v, 1.0e-6);
    // ...and the Thursday one the afternoon and the at-the-cut events
    BOOST_CHECK_CLOSE(jump({{wednesday, afternoon, v}}, wednesday + 1), v, 1.0e-6);
    BOOST_CHECK_CLOSE(jump({{wednesday, 10.0 / 24.0, v}}, wednesday + 1), v, 1.0e-6);
    BOOST_CHECK_SMALL(jump({{wednesday, afternoon, v}}, wednesday), 1.0e-12);

    // on a pillar date, the event belongs to the pillar's interval only if it
    // precedes the cut: the 1W pillar is Tuesday 9 January
    const Date oneWeek = fxExpiryDates(data.today, data.tenors, data.conventions.settlement())[0];
    auto variance = [&](const std::vector<FxVolEvent>& evs, const Date& d) {
        const FxPairMarket m = data.market().withEvents(evs);
        return m.volSurface()->atmVar(d);
    };
    // before the cut: released by the pillar, so the ATM variance the day
    // before is lower; after it: released in the next interval
    BOOST_CHECK_LT(variance({{oneWeek, morning, v}}, oneWeek - 1),
                   variance({}, oneWeek - 1) - 0.5 * v);
    BOOST_CHECK_CLOSE(variance({{oneWeek, afternoon, v}}, oneWeek - 1),
                      variance({}, oneWeek - 1), 1.0e-10);
    BOOST_CHECK_GT(variance({{oneWeek, afternoon, v}}, oneWeek + 1) -
                       variance({{oneWeek, afternoon, v}}, oneWeek),
                   variance({}, oneWeek + 1) - variance({}, oneWeek) + 0.5 * v);
}

BOOST_AUTO_TEST_CASE(testFxSurfaceRollHoldsEventlessVols) {
    BOOST_TEST_MESSAGE("Testing that the FX surface roll holds eventless vols by tenor...");

    ExplainMarket data;
    const Calendar cal = data.conventions.settlement().calendar();
    const Actual365Fixed dc;

    // quotes built from a flat eventless trading-time vol plus events; the
    // first event is released over the weekend roll, the second is not
    const Date friday(5, January, 2024), monday(8, January, 2024);
    const std::vector<FxVolEvent> events = {{Date(5, January, 2024), 0.5, 1.5e-5},
                                            {Date(10, January, 2024), 0.6, 2.0e-5}};
    const Volatility s = 0.08;
    auto marketFor = [&](const Date& date, const std::vector<FxVolEvent>& evs) {
        FxVolQuotes q = ExplainMarket::quotes();
        const TradingTimeTermStructure base(date, cal, data.config.holidayWeight);
        const std::vector<Date> pillars = fxExpiryDates(date, data.tenors, data.conventions.settlement());
        for (Size i = 0; i < pillars.size(); ++i) {
            const Real w = s * s * base.tradingTime(date, pillars[i]) +
                           fxEventVariance(evs, date, pillars[i], FxExpiryCut(10));
            q.atms[i] = std::sqrt(w / dc.yearFraction(date, pillars[i]));
            // a smile flat in vol, so that every point rolls like the ATM
            q.riskReversals[i] = {0.0, 0.0};
            q.butterflies[i] = {0.0, 0.0};
        }
        return data.market(date, 1.0850, 0.04, 0.0525).withQuotes(q).withEvents(evs);
    };

    // Thursday's market already contains Friday's event; roll it to Friday
    // (event released at the end of Friday), then over the weekend
    const FxPairMarket thursday = marketFor(Date(4, January, 2024), events);
    const FxPairMarket rolledToFriday = thursday.rolled(friday);
    const FxPairMarket expectedFriday = marketFor(friday, events);
    const FxPairMarket rolledToMonday = expectedFriday.rolled(monday);
    const FxPairMarket expectedMonday = marketFor(monday, events);
    for (Size i = 0; i < data.tenors.size(); ++i) {
        BOOST_CHECK_CLOSE(rolledToFriday.quotes().atms[i], expectedFriday.quotes().atms[i],
                          1.0e-10);
        BOOST_CHECK_CLOSE(rolledToMonday.quotes().atms[i], expectedMonday.quotes().atms[i],
                          1.0e-10);
        BOOST_CHECK_SMALL(rolledToMonday.quotes().riskReversals[i][0], 1.0e-14);
        BOOST_CHECK_SMALL(rolledToMonday.quotes().butterflies[i][1], 1.0e-14);
    }

    // the spot rolls along the forward, so the forward to each delivery is unchanged
    const Date spot0 = data.conventions.settlement().valueDate(friday);
    const Date spot1 = data.conventions.settlement().valueDate(monday);
    const Real fwdToSpot1 = expectedFriday.spot() *
                            expectedFriday.foreignCurve()->discount(spot1) /
                            expectedFriday.foreignCurve()->discount(spot0) /
                            (expectedFriday.domesticCurve()->discount(spot1) /
                             expectedFriday.domesticCurve()->discount(spot0));
    BOOST_CHECK_CLOSE(rolledToMonday.spot(), fwdToSpot1, 1.0e-12);
}

BOOST_AUTO_TEST_CASE(testFxPnlExplain) {
    BOOST_TEST_MESSAGE("Testing the FX vanilla P&L explain...");

    ExplainMarket data;
    const FxPairMarket today = data.market().withEvents({{Date(17, January, 2024), 0.5, 2.0e-5}});
    const Date next(3, January, 2024);
    const Date expiry = today.pillars()[2] - 5;  // between the 1M and 3M pillars
    const Real notional = 1.0e6;

    const std::vector<Real> moneynesses = {0.97, 1.0, 1.03};
    for (FxPnlExplainType explainType :
         {FxPnlExplainType::Black, FxPnlExplainType::StickyDelta, FxPnlExplainType::Bartlett}) {
    std::vector<FxPnlExplainResult> calls;
    for (Option::Type type : {Option::Call, Option::Put}) {
        for (Size k = 0; k < moneynesses.size(); ++k) {
            const Real strike = moneynesses[k] * 1.0850;

            // no market move: the next market is the rolled one, so only
            // theta and the roll are left, up to the roll's own second order
            const FxPairMarket rolled = today.rolled(next);
            const auto still =
                fxVanillaPnlExplain(type, strike, expiry, notional, today, rolled, explainType);
            printExplain("no move", still);
            // the residual is the roll's second order, excluded from the volga by design
            BOOST_CHECK_SMALL(still.residual, 0.01 * std::fabs(still.total));
            BOOST_CHECK_SMALL(still.delta, 1.0e-12 * notional);
            BOOST_CHECK_SMALL(still.vegaAtm + still.vegaRiskReversal + still.vegaButterfly,
                              1.0e-12 * notional);
            BOOST_CHECK_SMALL(still.spotSmileVega, 1.0e-12 * notional);
            BOOST_CHECK_CLOSE(still.volNext, still.volRolled, 1.0e-10);
            BOOST_CHECK_CLOSE(explainedSum(still) + still.residual, still.total, 1.0e-10);

            // a market move: spot, rates, every quote and the event's variance
            FxVolQuotes q = rolled.quotes();
            for (Size i = 0; i < q.atms.size(); ++i) {
                q.atms[i] += 0.0020;
                for (Size j = 0; j < 2; ++j) {
                    q.riskReversals[i][j] -= 0.0010;
                    q.butterflies[i][j] += 0.0005;
                }
            }
            const FxPairMarket moved = data.market(next, 1.0850 * 1.004, 0.0405, 0.0520)
                                           .withQuotes(q)
                                           .withEvents({{Date(17, January, 2024), 0.5, 2.5e-5}});
            const auto r =
                fxVanillaPnlExplain(type, strike, expiry, notional, today, moved, explainType);
            printExplain("moved", r);
            // the breakdown depends on the type, the total does not
            const auto black = fxVanillaPnlExplain(type, strike, expiry, notional, today, moved,
                                                   FxPnlExplainType::Black);
            BOOST_CHECK_CLOSE(r.total, black.total, 1.0e-10);
            if (explainType != FxPnlExplainType::Black) {
                BOOST_CHECK_EQUAL(r.spotSmileVega, 0.0);
                BOOST_CHECK_EQUAL(r.spotSmileVanna, 0.0);
            }
            BOOST_CHECK_CLOSE(explainedSum(r) + r.residual, r.total, 1.0e-10);
            BOOST_CHECK_CLOSE(r.forwardRolled, r.forwardToday, 1.0e-10);
            // the expansion explains the move up to a small residual
            BOOST_CHECK_SMALL(r.residual, 0.02 * std::fabs(r.total));
            const Real sign = type == Option::Call ? 1.0 : -1.0;
            BOOST_CHECK_GT(sign * r.delta * (r.forwardNext - r.forwardRolled), 0.0);

            if (type == Option::Call) {
                calls.push_back(r);
            } else {
                // vol terms depend on the strike and expiry only, not on the parity
                const auto& c = calls[k];
                BOOST_CHECK_CLOSE(r.vegaAtm, c.vegaAtm, 1.0e-10);
                BOOST_CHECK_CLOSE(r.vegaRiskReversal, c.vegaRiskReversal, 1.0e-10);
                BOOST_CHECK_CLOSE(r.volRollAtm, c.volRollAtm, 1.0e-10);
                BOOST_CHECK_CLOSE(r.volga, c.volga, 1.0e-10);
                BOOST_CHECK_CLOSE(r.gamma, c.gamma, 1.0e-10);
            }
        }
    }
    }
}

BOOST_AUTO_TEST_CASE(testFxPnlExplainBartlettVega) {
    BOOST_TEST_MESSAGE(
        "Testing that the Bartlett P&L explain leaves only unexpected vol moves in vega...");

    ExplainMarket data;
    const FxPairMarket today = data.market();
    const Date next(3, January, 2024);
    const Date expiry = today.pillars()[2] - 5;
    const FxPairMarket rolled = today.rolled(next);

    // the next market's ATMs move exactly as today's smiles expect given
    // each pillar's forward move; nothing else moves but the spot
    const FxPairMarket todayStrangles = today.smileStrangles();
    FxVolQuotes q = rolled.quotes();
    for (Size i = 0; i < data.tenors.size(); ++i) {
        const Real s =
            todayStrangles.volSurface()->pillarSmileSection(i)->atmVolForwardSensitivity();
        BOOST_CHECK(s != 0.0);
        q.atms[i] += s * 0.004;  // same curves, so every forward moves by the spot's 0.4%
    }
    const FxPairMarket moved = rolled.withSpot(rolled.spot() * 1.004).withQuotes(q);

    for (Real moneyness : {0.97, 1.0, 1.03}) {
        const Real strike = moneyness * 1.0850;
        const auto bartlett = fxVanillaPnlExplain(Option::Call, strike, expiry, 1.0e6, today,
                                                  moved, FxPnlExplainType::Bartlett);
        const auto sticky = fxVanillaPnlExplain(Option::Call, strike, expiry, 1.0e6, today,
                                                moved, FxPnlExplainType::StickyDelta);
        // the expected ATM move is in the Bartlett delta, not in its vega
        // (zero up to rounding in the pillar forwards and the smile fits)
        BOOST_CHECK_SMALL(bartlett.vegaAtm, 1.0e-8 * std::fabs(sticky.vegaAtm));
        BOOST_CHECK_SMALL(bartlett.vannaAtm, 1.0e-8 * std::fabs(sticky.vegaAtm));
        BOOST_CHECK_GT(std::fabs(sticky.vegaAtm), 1.0);
        BOOST_CHECK_CLOSE(bartlett.total, sticky.total, 1.0e-10);
        BOOST_CHECK_SMALL(bartlett.residual, 0.02 * std::fabs(bartlett.total));
    }
}

BOOST_AUTO_TEST_CASE(testFxPnlExplainEventReleasedOvernight) {
    BOOST_TEST_MESSAGE("Testing that the FX P&L explain rolls off an event released overnight...");

    ExplainMarket data;
    const Date next(3, January, 2024);
    const Date expiry = fxExpiryDates(data.today, data.tenors, data.conventions.settlement())[1] + 3;  // after the 1M pillar
    const Real v = 2.0e-5;
    const Actual365Fixed dc;

    // the same quotes with and without an event released at the end of the next date
    const FxPairMarket without = data.market(), withEvent = without.withEvents({{next, 0.5, v}});

    auto rolledVariances = [&](const FxPairMarket& today) {
        const FxPairMarket rolled = today.rolled(next);
        const Real strike = 1.0850;
        const auto r = fxVanillaPnlExplain(Option::Call, strike, expiry, 1.0e6, today, rolled);
        return std::make_pair(r.volToday * r.volToday * dc.yearFraction(data.today, expiry),
                              r.volRolled * r.volRolled * dc.yearFraction(next, expiry));
    };
    const auto [w0, w1] = rolledVariances(withEvent);
    const auto [u0, u1] = rolledVariances(without);
    // with the event the same quotes leave less variance for each ordinary
    // day, so the variance lost overnight is larger by the event's less the
    // smaller loss of the ordinary day: v times the remaining eventless trading
    // time over today's (up to the interpolation between the pillars)
    const Calendar& cal = data.conventions.settlement().calendar();
    const Real weight = data.config.holidayWeight;
    const TradingTimeTermStructure base0(data.today, cal, weight), base1(next, cal, weight);
    const Real expected =
        v * base1.tradingTime(next, expiry) / base0.tradingTime(data.today, expiry);
    BOOST_CHECK_CLOSE((w0 - w1) - (u0 - u1), expected, 2.0);
    BOOST_CHECK_LT((w0 - w1) - (u0 - u1), v);
}

// ─────────────────────────────────────────────────────────────────────────────
//  FX pair conventions and markets
// ─────────────────────────────────────────────────────────────────────────────

namespace {

    FxPairConventions pairConventions(const std::string& foreign, const std::string& domestic) {
        return FxPairConventions(foreign, domestic, FxSettleConvention(WeekendsOnly(), 2),
                                 FxExpiryCut(10), DeltaVolQuote::Fwd, DeltaVolQuote::AtmFwd,
                                 FxRrBfQuotes::SmileStrangle);
    }

}

BOOST_AUTO_TEST_CASE(testFxPairConventions) {
    BOOST_TEST_MESSAGE("Testing FX pair conventions...");

    const FxPairConventions eurusd = pairConventions("EUR", "USD");
    BOOST_CHECK_EQUAL(eurusd.name(), "EURUSD");
    BOOST_CHECK(eurusd.withFlyType(FxRrBfQuotes::MarketStrangle).flyType() ==
                FxRrBfQuotes::MarketStrangle);
    BOOST_CHECK_THROW(pairConventions("EUR", "EUR"), Error);
    BOOST_CHECK_THROW(pairConventions("", "USD"), Error);

    // the tenors and deltas are the quotes': their expiries are the pillars,
    // and each tenor needs a quote for each delta
    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    BOOST_REQUIRE_EQUAL(market.pillars().size(), Size(2));
    BOOST_CHECK_EQUAL(market.pillars()[0], Date(2, April, 2024));
    BOOST_CHECK_EQUAL(market.pillars()[1], Date(2, July, 2024));
    auto withQuotes = [&](std::vector<Period> tenors, std::vector<Real> deltas) {
        FxVolQuotes q = market.quotes();
        q.tenors = std::move(tenors);
        q.deltas = std::move(deltas);
        return market.withQuotes(q);
    };
    BOOST_CHECK_THROW(withQuotes({}, {0.25, 0.10}), Error);
    BOOST_CHECK_THROW(withQuotes({3 * Months}, {0.25, 0.10}), Error);
    BOOST_CHECK_THROW(withQuotes({3 * Months, 6 * Months}, {}), Error);
    BOOST_CHECK_THROW(withQuotes({3 * Months, 6 * Months}, {0.25, 0.5}), Error);
    BOOST_CHECK_THROW(withQuotes({3 * Months, 6 * Months}, {0.25}), Error);
}

BOOST_AUTO_TEST_CASE(testFxPairMarketForwardsAgree) {
    BOOST_TEST_MESSAGE("Testing that an FX pair market's surface and processes share its "
                       "forward...");

    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const auto black = market.blackProcess();
    for (const Date& expiry : {Date(9, January, 2024), mkt.expiry3M, Date(5, May, 2024)}) {
        const Real fwd = market.forward(expiry);
        BOOST_CHECK_CLOSE(market.volSurface()->fwd(expiry), fwd, 1.0e-12);
        const Real processForward = market.spot() * black->dividendYield()->discount(expiry) /
                                    black->riskFreeRate()->discount(expiry);
        BOOST_CHECK_CLOSE(processForward, fwd, 1.0e-10);
        // the same surface and forward as the test market's own surface
        BOOST_CHECK_CLOSE(mkt.surface->fwd(expiry), fwd, 1.0e-12);
        BOOST_CHECK_CLOSE(market.marketVol(expiry, 1.05 * fwd),
                          mkt.surface->marketVol(expiry, 1.05 * fwd), 1.0e-10);
    }
}

BOOST_AUTO_TEST_CASE(testFxPairMarketIsImmutable) {
    BOOST_TEST_MESSAGE("Testing that an FX pair market does not change...");

    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Real K = 1.10;
    const Volatility vol = market.marketVol(mkt.expiry3M, K);

    // other markets leave this one as it was...
    const FxPairMarket moved = market.withSpot(1.10);
    FxVolQuotes bumped = market.quotes();
    bumped.atms[0] += 0.01;
    const FxPairMarket higher = market.withQuotes(bumped);
    BOOST_CHECK(std::fabs(moved.marketVol(mkt.expiry3M, K) - vol) > 1.0e-6);
    BOOST_CHECK_GT(higher.marketVol(mkt.expiry3M, K), vol + 0.005);
    BOOST_CHECK_EQUAL(market.spot(), mkt.spot->value());
    BOOST_CHECK_EQUAL(market.marketVol(mkt.expiry3M, K), vol);

    // ...and so do the greeks, which bump copies
    FxVanillaBumpRisk riskCalc(mkt.makeAtmCall(), market, 1.0e6, 0.001, 0.01, 0.001, 0.001, 50,
                               50);
    riskCalc.calculate();
    BOOST_CHECK_EQUAL(market.marketVol(mkt.expiry3M, K), vol);

    // its dates are fixed: a later evaluation date does not move its surface,
    // but the greeks need the evaluation date to be the market's
    Settings::instance().evaluationDate() = mkt.today + 1;
    BOOST_CHECK_EQUAL(market.marketVol(mkt.expiry3M, K), vol);
    BOOST_CHECK_THROW(riskCalc.calculate(), Error);
}

BOOST_AUTO_TEST_CASE(testFxPairMarketModelChoice) {
    BOOST_TEST_MESSAGE("Testing FX pair markets with smile models chosen at run time...");

    FxMarket mkt;
    const FxPairMarket sabr = mkt.pairMarket();
    // the model is the one chosen, whatever the interpolation; at a pillar,
    // the quotes read off the surface are those of the pillar's smile (which
    // misses the market's: even SVI's five parameters do not fit this put
    // skew exactly, its wings being bounded)
    for (FxVolInterpolation interpolation : {FxVolInterpolation::Ncp, FxVolInterpolation::Clark}) {
        const FxPairMarket svi(sabr.asOf(), sabr.conventions(), sabr.spot(), sabr.foreignCurve(),
                               sabr.domesticCurve(), sabr.quotes(), {},
                               FxVolSurfaceConfig(FxSmileModel::Svi, interpolation, 0.2));
        for (Size i = 0; i < svi.pillars().size(); ++i) {
            const auto section = svi.volSurface()->pillarSmileSection(i);
            BOOST_CHECK(ext::dynamic_pointer_cast<FxSviSmileSection>(section));
            const FxExpiryQuotes q = svi.expiryQuotes(svi.pillars()[i]);
            BOOST_CHECK_SMALL(q.atm - section->atmVol(), 1.0e-10);
            for (Size j = 0; j < 2; ++j) {
                const Real d = svi.quotes().deltas[j];
                const Volatility call = section->volByDelta(d, Option::Call);
                const Volatility put = section->volByDelta(-d, Option::Put);
                BOOST_CHECK_SMALL(q.riskReversals[j] - (call - put), 1.0e-10);
                BOOST_CHECK_SMALL(q.butterflies[j] - ((call + put) / 2.0 - section->atmVol()),
                                  1.0e-10);
            }
        }
    }
    // every model builds a surface, whose market vols at a pillar are its
    // pillar smile's
    for (FxSmileModel model :
         {FxSmileModel::Sabr, FxSmileModel::Svi, FxSmileModel::Polynomial, FxSmileModel::Quadratic,
          FxSmileModel::CostFlatDynamics, FxSmileModel::CostScaledDynamics,
          FxSmileModel::CostStickyDelta, FxSmileModel::CostStickyDeltaConvex}) {
        const FxPairMarket m(sabr.asOf(), sabr.conventions(), sabr.spot(), sabr.foreignCurve(),
                             sabr.domesticCurve(), sabr.quotes(), {}, FxVolSurfaceConfig(model));
        BOOST_TEST_INFO(model);
        BOOST_CHECK(m.volSurface()->smileModel() == model);
        const Date& pillar = m.pillars()[0];
        const Real K = 1.02 * m.forward(pillar);
        BOOST_CHECK_CLOSE(m.marketVol(pillar, K),
                          m.volSurface()->pillarSmileSection(0)->volByStrike(K), 1.0e-8);
    }

    // the models differ off the quotes
    const FxPairMarket polynomial(sabr.asOf(), sabr.conventions(), sabr.spot(),
                                  sabr.foreignCurve(), sabr.domesticCurve(), sabr.quotes(), {},
                                  FxVolSurfaceConfig(FxSmileModel::Polynomial));
    const Real farStrike = 0.9 * sabr.forward(mkt.expiry3M);
    BOOST_CHECK(std::fabs(polynomial.marketVol(mkt.expiry3M, farStrike) -
                          sabr.marketVol(mkt.expiry3M, farStrike)) > 1.0e-5);

    // the quotes must match the conventions' tenors and deltas
    FxVolQuotes missing = sabr.quotes();
    missing.atms.pop_back();
    BOOST_CHECK_THROW(sabr.withQuotes(missing).volSurface(), Error);
}

BOOST_AUTO_TEST_CASE(testFxPairMarketRoll) {
    BOOST_TEST_MESSAGE("Testing the roll of an FX pair market...");

    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Date next(3, January, 2024);
    const FxPairMarket rolled = market.rolled(next);
    BOOST_CHECK_EQUAL(rolled.asOf(), next);
    BOOST_CHECK_EQUAL(rolled.pillars()[0],
                      fxExpiryDates(next, market.quotes().tenors, market.conventions().settlement())[0]);
    // the spot rolls along the forward: every forward to a delivery is unchanged
    for (const Date& expiry : {mkt.expiry3M, Date(5, May, 2024)})
        BOOST_CHECK_CLOSE(rolled.forward(expiry), market.forward(expiry), 1.0e-12);
    BOOST_CHECK_THROW(market.rolled(market.asOf()), Error);

    // curves built at a fixed date, as from quotes, start at the next date
    // once rolled, their forwards unchanged; theta, priced on the rolled
    // market, needs them to
    const FxTestMarket real = eurusdJan2024();
    const FxPairMarket& today = real.market;
    const Date tomorrow = today.conventions().settlement().calendar().advance(today.asOf(), 1, Days);
    const FxPairMarket realRolled = today.rolled(tomorrow);
    BOOST_CHECK_EQUAL(today.foreignCurve()->referenceDate(), today.asOf());
    BOOST_CHECK_EQUAL(realRolled.foreignCurve()->referenceDate(), tomorrow);
    BOOST_CHECK_EQUAL(realRolled.domesticCurve()->referenceDate(), tomorrow);
    for (const Date& expiry : {today.pillars()[5], today.pillars()[8]})
        BOOST_CHECK_CLOSE(realRolled.forward(expiry), today.forward(expiry), 1.0e-12);
    const Date expiry = today.pillars()[5];
    auto call = ext::make_shared<VanillaOption>(
        ext::make_shared<PlainVanillaPayoff>(Option::Call, today.forward(expiry)),
        ext::make_shared<EuropeanExercise>(expiry));
    BOOST_CHECK_LT(FxVanillaBumpRisk(call, today).calculate().theta, 0.0);
}

BOOST_AUTO_TEST_CASE(testFxVolSurfaceTimeAxes) {
    BOOST_TEST_MESSAGE("Testing the time axes of an FX variance surface...");

    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const auto& surface = market.volSurface();
    const FxVarianceSurface& fx = *market.volSurface();

    // the surface's axis is trading time
    BOOST_CHECK_EQUAL(surface->dayCounter().name(), "Trading time");

    const Actual365Fixed dc;
    for (const Date& d : {Date(9, January, 2024), Date(13, January, 2024), mkt.expiry3M,
                          Date(5, May, 2024), mkt.expiry6M}) {
        const Real fwd = market.forward(d);
        const Time t = dc.yearFraction(mkt.today, d);
        const Time tau = surface->timeFromReference(d);
        for (Real m : {0.95, 1.0, 1.05}) {
            const Real K = m * fwd;
            // total variance at a date is the same on both axes, the vols
            // differ by the clocks: blackVol is per year of trading time,
            // marketVol per year of calendar time, as quoted
            BOOST_CHECK_CLOSE(fx.marketVol(d, K) * std::sqrt(t),
                              surface->blackVol(d, K) * std::sqrt(tau), 1.0e-10);
        }
    }

    // at a pillar, the market vols are the pillar smile's
    for (Size i = 0; i < market.pillars().size(); ++i) {
        const Date& pillar = market.pillars()[i];
        const auto section = fx.pillarSmileSection(i);
        for (Real m : {0.95, 1.0, 1.05}) {
            const Real K = m * market.forward(pillar);
            BOOST_CHECK_CLOSE(fx.marketVol(pillar, K), section->volByStrike(K), 1.0e-8);
        }
        BOOST_CHECK_CLOSE(fx.atmVol(pillar), section->atmVol(), 1.0e-8);
    }

    // a process needs the surface and its curves on the same axis
    const FxSettleConvention& settlement = market.conventions().settlement();
    BOOST_CHECK_THROW(makeFxLocalVolProcess(market.spotQuote(), market.foreignCurve(),
                                            market.domesticCurve(), settlement,
                                            Handle<BlackVolTermStructure>(surface)),
                      Error);
    BOOST_CHECK_NO_THROW(makeFxLocalVolProcess(
        market.spotQuote(), market.tradingTimeForeignCurve(), market.tradingTimeDomesticCurve(),
        settlement, Handle<BlackVolTermStructure>(surface)));
}

// ─────────────────────────────────────────────────────────────────────────────
//  Markets from real quotes (fxtestmarkets.hpp)
// ─────────────────────────────────────────────────────────────────────────────

BOOST_AUTO_TEST_CASE(testFxTestMarketCurvesRepriceTheirQuotes) {
    BOOST_TEST_MESSAGE("Testing that the real-quote test markets' curves reprice their quotes...");

    for (const FxTestMarket& t : {eurusdJan2024(), usdzarMar2020()}) {
        const FxPairMarket& m = t.market;
        Settings::instance().evaluationDate() = m.asOf();
        const std::string name = m.conventions().name();
        const FxSettleConvention& settlement = m.conventions().settlement();
        const Calendar& calendar = settlement.calendar();
        const YieldTermStructure& foreign = **m.foreignCurve();
        const YieldTermStructure& domestic = **m.domesticCurve();
        BOOST_CHECK_EQUAL(foreign.referenceDate(), m.asOf());
        BOOST_CHECK_EQUAL(domestic.referenceDate(), m.asOf());

        // the outright between two dates, from the curves
        auto outright = [&](Real start, const Date& from, const Date& to) {
            return start * (foreign.discount(to) / foreign.discount(from)) /
                   (domestic.discount(to) / domestic.discount(from));
        };
        const Date today = m.asOf(), tomorrow = calendar.advance(today, 1, Days);
        const Date spotDate = settlement.valueDate(today);
        const FxForwardQuotes& q = t.forwards;
        const Real tol = 1.0e-10 * q.spot;
        BOOST_TEST_INFO(name);
        BOOST_CHECK_SMALL(outright(q.spot - q.tn, tomorrow, spotDate) - q.spot, tol);
        BOOST_CHECK_SMALL(outright(q.spot - q.tn - q.on, today, tomorrow) - (q.spot - q.tn), tol);
        BOOST_CHECK_SMALL(
            outright(q.spot, spotDate, calendar.advance(spotDate, 1, Days)) - q.spot - q.sn, tol);
        for (Size i = 0; i < q.tenors.size(); ++i) {
            const Date delivery =
                calendar.advance(spotDate, q.tenors[i], ModifiedFollowing, true);
            BOOST_TEST_INFO(name << " " << q.tenors[i]);
            BOOST_CHECK_SMALL(outright(q.spot, spotDate, delivery) - q.spot - q.points[i], tol);
        }

        // the USD curve reprices its OIS
        const Handle<YieldTermStructure>& usd =
            m.conventions().foreignCurrency() == "USD" ? m.foreignCurve() : m.domesticCurve();
        const auto index = ext::dynamic_pointer_cast<OvernightIndex>(t.ois.index->clone(usd));
        for (Size i = 0; i < t.ois.tenors.size(); ++i) {
            const ext::shared_ptr<OvernightIndexedSwap> swap =
                MakeOIS(t.ois.tenors[i], index)
                    .withFixedRate(t.ois.rates[i])
                    .withSettlementDays(2)
                    .withPaymentLag(2)
                    .withTelescopicValueDates(true)
                    .withPaymentAdjustment(ModifiedFollowing)
                    .withDiscountingTermStructure(usd);
            BOOST_TEST_INFO(name << " OIS " << t.ois.tenors[i]);
            BOOST_CHECK_SMALL(swap->fairRate() - t.ois.rates[i], 1.0e-10);
        }
    }
}

BOOST_AUTO_TEST_CASE(testFxTestMarketSurfacesFitTheirQuotes) {
    BOOST_TEST_MESSAGE("Testing the real-quote test markets' vol surfaces against their quotes...");

    // EUR/USD with SABR, to 7.6bp at worst (the 1M 10D risk reversal);
    // USD/ZAR with SVI, which fits its call skew exactly, where SABR misses
    // the 10D risk reversals by up to 51bp
    struct Case {
        FxTestMarket (*make)(const FxVolSurfaceConfig&);
        FxSmileModel model;
        Real tolerance;
    };
    for (const Case& c : {Case{eurusdJan2024, FxSmileModel::Sabr, 10.0e-4},
                          Case{usdzarMar2020, FxSmileModel::Svi, 1.0e-8}}) {
        const FxPairMarket m = c.make(FxVolSurfaceConfig(c.model)).market;
        Settings::instance().evaluationDate() = m.asOf();
        const FxVolQuotes& quotes = m.quotes();
        for (Size i = 0; i < m.pillars().size(); ++i) {
            const FxExpiryQuotes q = m.expiryQuotes(m.pillars()[i]);
            BOOST_TEST_INFO(m.conventions().name() << " " << quotes.tenors[i]);
            BOOST_CHECK_SMALL(q.atm - quotes.atms[i], c.tolerance);
            for (Size j = 0; j < quotes.deltas.size(); ++j) {
                BOOST_CHECK_SMALL(q.riskReversals[j] - quotes.riskReversals[i][j], c.tolerance);
                BOOST_CHECK_SMALL(q.butterflies[j] - quotes.butterflies[i][j], c.tolerance);
            }
        }

        // local vol defined everywhere within 2.5 standard deviations to 2Y
        const auto process = m.localVolProcess();
        const auto& localVol = process->localVolatility();
        for (Integer day = 1; day < 730; day += 7) {
            const Date d = m.asOf() + day;
            const Real fwd = m.forward(d);
            const Real stdDev = m.marketVol(d, fwd) * std::sqrt(day / 365.0);
            for (Real z : {-2.5, -1.0, 0.0, 1.0, 2.5}) {
                Volatility vol = Null<Volatility>();
                BOOST_TEST_INFO(m.conventions().name() << " " << d << " z " << z);
                BOOST_CHECK_NO_THROW(vol = localVol->localVol(process->time(d) + 1.0e-4,
                                                              fwd * std::exp(z * stdDev), true));
                BOOST_CHECK(vol > 0.0);
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(testNcpInterpolationHasFlatForwardAtmVariance) {
    BOOST_TEST_MESSAGE("Testing that NCP interpolation keeps the ATM total variance linear in trading time...");

    // Interpolating the normed call price, nearly linear in total vol at
    // the money, with the trading-time weight made the ATM total vol linear
    // in trading time: the ATM vol sagged between pillars (by 4 to 12bp on
    // this market, 100bp between 1D and 1W) and its forward variance ramped
    // up through each interval and dropped at the pillar.  The weight is
    // now mapped so that the ATM total variance is linear, as with flat
    // forward variance (Clark), which the ATM vols match.
    const FxPairMarket ncp =
        eurusdJan2024(FxVolSurfaceConfig(FxSmileModel::Sabr, FxVolInterpolation::Ncp)).market;
    const FxPairMarket clark =
        eurusdJan2024(FxVolSurfaceConfig(FxSmileModel::Sabr, FxVolInterpolation::Clark)).market;
    Settings::instance().evaluationDate() = ncp.asOf();
    const std::vector<Date>& pillars = ncp.pillars();
    for (Size i = 0; i + 1 < pillars.size(); ++i) {
        for (Date d = pillars[i] + 1; d < pillars[i + 1]; d += 3) {
            const Real fwd = ncp.forward(d);
            BOOST_TEST_INFO(d);
            BOOST_CHECK_SMALL(ncp.marketVol(d, fwd) - clark.marketVol(d, fwd), 1.0e-5);
        }
    }

    // the ATM forward variance over each business day of an interval (1M
    // to 2M) varies as little as Clark's, by the moving ATM strike and the
    // US holiday, not ramping up by 31% as it did
    auto range = [&](const FxPairMarket& market) {
        const auto process = market.localVolProcess();
        const auto& surface = market.volSurface();
        Real lo = QL_MAX_REAL, hi = 0.0;
        for (Date d = pillars[3] + 1; d + 1 < pillars[4]; ++d) {
            if (d.weekday() == Saturday || d.weekday() == Sunday)
                continue;
            const Time t0 = process->time(d), t1 = process->time(d + 1);
            const Real fwd = market.forward(d);
            const Real fv = (surface->blackVariance(t1, fwd, true) -
                             surface->blackVariance(t0, fwd, true)) /
                            (t1 - t0);
            lo = std::min(lo, fv);
            hi = std::max(hi, fv);
        }
        return hi / lo;
    };
    const Real ncpRange = range(ncp), clarkRange = range(clark);
    BOOST_CHECK_LT(ncpRange, 1.05);
    BOOST_CHECK_SMALL(ncpRange - clarkRange, 0.01);
}

BOOST_AUTO_TEST_CASE(testFxPairConventionsLongDatedDelta) {
    BOOST_TEST_MESSAGE("Testing the long-dated delta convention of FX pair conventions...");

    const FxSettleConvention settlement(WeekendsOnly(), 2);
    const FxPairConventions eurusd("EUR", "USD", settlement, FxExpiryCut(10), DeltaVolQuote::Spot,
                                   DeltaVolQuote::AtmDeltaNeutral, FxRrBfQuotes::SmileStrangle,
                                   DeltaVolQuote::Fwd);
    const Date today(2, January, 2024);
    BOOST_CHECK_EQUAL(eurusd.longDatedAfter(), 1 * Years);
    BOOST_CHECK(eurusd.deltaType(today, fxExpiryDate(today, 6 * Months, settlement)) == DeltaVolQuote::Spot);
    BOOST_CHECK(eurusd.deltaType(today, fxExpiryDate(today, 1 * Years, settlement)) == DeltaVolQuote::Spot);
    BOOST_CHECK(eurusd.deltaType(today, fxExpiryDate(today, 1 * Years, settlement) + 1) == DeltaVolQuote::Fwd);
    BOOST_CHECK(eurusd.deltaType(today, fxExpiryDate(today, 18 * Months, settlement)) == DeltaVolQuote::Fwd);

    // one convention throughout unless given
    const FxPairConventions single("EUR", "USD", settlement, FxExpiryCut(10), DeltaVolQuote::Spot,
                                   DeltaVolQuote::AtmDeltaNeutral, FxRrBfQuotes::SmileStrangle);
    BOOST_CHECK(single.longDatedDeltaType() == DeltaVolQuote::Spot);
    BOOST_CHECK(single.deltaType(today, today + 3650) == DeltaVolQuote::Spot);

    // premium adjustment does not change with the tenor, and the tenor is positive
    BOOST_CHECK_THROW(FxPairConventions("USD", "JPY", settlement, FxExpiryCut(10),
                                        DeltaVolQuote::PaSpot, DeltaVolQuote::AtmDeltaNeutral,
                                        FxRrBfQuotes::SmileStrangle, DeltaVolQuote::Fwd),
                      Error);
    BOOST_CHECK_THROW(FxPairConventions("EUR", "USD", settlement, FxExpiryCut(10),
                                        DeltaVolQuote::Spot, DeltaVolQuote::AtmDeltaNeutral,
                                        FxRrBfQuotes::SmileStrangle, DeltaVolQuote::Fwd,
                                        0 * Years),
                      Error);
}

BOOST_AUTO_TEST_CASE(testFxSurfaceWithLongDatedDeltaConvention) {
    BOOST_TEST_MESSAGE("Testing FX surfaces whose delta convention changes after 1Y...");

    // the real-quote markets, with their quotes beyond 1Y read as forward
    // (premium-adjusted forward) deltas: the pillars are built in their
    // tenors' conventions, the grid in its expiries', across the switch
    struct Case {
        FxTestMarket (*make)(const FxVolSurfaceConfig&);
        FxSmileModel model;
        DeltaVolQuote::DeltaType longDated;
        Real fitTolerance;  // as in testFxTestMarketSurfacesFitTheirQuotes
    };
    for (const Case& c : {Case{eurusdJan2024, FxSmileModel::Sabr, DeltaVolQuote::Fwd, 10.0e-4},
                          Case{usdzarMar2020, FxSmileModel::Svi, DeltaVolQuote::PaFwd, 1.0e-8}}) {
        std::map<FxVolInterpolation, FxPairMarket> markets;
        for (FxVolInterpolation interpolation :
             {FxVolInterpolation::Ncp, FxVolInterpolation::Clark}) {
            const FxPairMarket base = c.make(FxVolSurfaceConfig(c.model, interpolation)).market;
            const FxPairConventions& b = base.conventions();
            const FxPairConventions conventions(b.foreignCurrency(), b.domesticCurrency(),
                                                b.settlement(), b.cut(), b.deltaType(),
                                                b.atmType(), b.flyType(), c.longDated);
            markets.emplace(interpolation,
                            FxPairMarket(base.asOf(), conventions, base.spot(),
                                         base.foreignCurve(), base.domesticCurve(), base.quotes(),
                                         {}, FxVolSurfaceConfig(c.model, interpolation)));
        }
        const FxPairMarket& m = markets.at(FxVolInterpolation::Ncp);
        Settings::instance().evaluationDate() = m.asOf();
        const std::string name = m.conventions().name();
        const FxVolQuotes& quotes = m.quotes();
        const auto& surface = m.volSurface();
        const Date oneYear = fxExpiryDate(m.asOf(), 1 * Years, m.conventions().settlement());

        // each pillar in its tenor's convention, repricing its quotes in it
        for (Size i = 0; i < m.pillars().size(); ++i) {
            const Date& pillar = m.pillars()[i];
            const DeltaVolQuote::DeltaType expected =
                pillar > oneYear ? c.longDated : m.conventions().deltaType();
            BOOST_TEST_INFO(name << " " << quotes.tenors[i]);
            BOOST_CHECK(surface->pillarSmileSection(i)->deltaType() == expected);
            const FxExpiryQuotes q = m.expiryQuotes(pillar);
            BOOST_CHECK_SMALL(q.atm - quotes.atms[i], c.fitTolerance);
            for (Size j = 0; j < quotes.deltas.size(); ++j) {
                BOOST_CHECK_SMALL(q.riskReversals[j] - quotes.riskReversals[i][j], c.fitTolerance);
                BOOST_CHECK_SMALL(q.butterflies[j] - quotes.butterflies[i][j], c.fitTolerance);
            }
        }

        // no calendar arbitrage, through the switch too, and the two
        // interpolations' ATM vols agree (both flat forward variance)
        const FxPairMarket& clark = markets.at(FxVolInterpolation::Clark);
        for (const FxPairMarket* market : {&m, &clark}) {
            std::vector<Real> previous;
            for (Date d = m.asOf() + 1; d <= m.pillars().back(); d += 3) {
                const Real fwd = market->forward(d), t = (d - m.asOf()) / 365.0;
                std::vector<Real> w;
                for (Real x : {-0.15, -0.05, 0.0, 0.05, 0.15}) {
                    const Volatility v = market->marketVol(d, fwd * std::exp(x));
                    w.push_back(v * v * t);
                }
                for (Size k = 0; k < previous.size(); ++k) {
                    BOOST_TEST_INFO(name << " " << d);
                    BOOST_CHECK_GE(w[k], previous[k] - 1.0e-14);
                }
                previous = w;
            }
        }
        // (to 0.2bp: NCP's normed call price is only nearly linear in total
        // vol, which shows at USDZAR's 16% vols as it did before the switch)
        for (Date d = oneYear - 30; d < m.pillars()[9]; d += 5) {
            const Real fwd = m.forward(d);
            BOOST_TEST_INFO(name << " " << d);
            BOOST_CHECK_SMALL(m.marketVol(d, fwd) - clark.marketVol(d, fwd), 2.0e-5);
        }
    }
}

namespace {

    // the strikes of the 10 and 25-delta puts, the ATM and the 25 and
    // 10-delta calls of the surface's smile at an expiry, in the market's
    // conventions at the smile's own vols
    std::vector<Real> quotedStrikes(const FxPairMarket& m, const Date& expiry) {
        const auto [dfor, ddom] = m.settlementDiscounts(expiry);
        const Time t = Actual365Fixed().yearFraction(m.asOf(), expiry);
        const DeltaVolQuote::DeltaType deltaType = m.conventions().deltaType(m.asOf(), expiry);
        auto calculator = [&](Option::Type type, Real k) {
            return BlackDeltaCalculator(type, deltaType, m.spot(), ddom, dfor,
                                        m.marketVol(expiry, k) * std::sqrt(t));
        };
        auto solve = [&](auto strikeAt) {
            Real k = m.forward(expiry);
            for (Size i = 0; i < 200; ++i)
                k = strikeAt(k);
            return k;
        };
        std::vector<Real> strikes;
        for (Real d : {-0.10, -0.25})
            strikes.push_back(
                solve([&](Real k) { return calculator(Option::Put, k).strikeFromDelta(d); }));
        strikes.push_back(solve([&](Real k) {
            return calculator(Option::Call, k).atmStrike(m.conventions().atmType());
        }));
        for (Real d : {0.25, 0.10})
            strikes.push_back(
                solve([&](Real k) { return calculator(Option::Call, k).strikeFromDelta(d); }));
        return strikes;
    }

}

BOOST_AUTO_TEST_CASE(testLocalSmileSensitivities) {
    BOOST_TEST_MESSAGE("Testing the sensitivities of a smile to the quotes of its own expiry...");

    // EUR/USD with SABR: stable in the bump, and at a pillar the same as
    // bumping the pillar's quote through the whole surface
    {
        const FxPairMarket m = eurusdJan2024(FxVolSurfaceConfig(FxSmileModel::Sabr)).market;
        Settings::instance().evaluationDate() = m.asOf();
        const auto& settlement = m.conventions().settlement();
        const Date fourMonths = fxExpiryDate(m.asOf(), 4 * Months, settlement);
        const std::vector<Real> strikes = quotedStrikes(m, fourMonths);
        const auto refit = FxSmileSensitivityMethod::Refit;
        const auto small = m.localSmileSensitivities(fourMonths, strikes, 5.0e-4, refit);
        const auto large = m.localSmileSensitivities(fourMonths, strikes, 2.0e-3, refit);
        for (Size i = 0; i < strikes.size(); ++i) {
            BOOST_TEST_INFO("4M strike " << strikes[i]);
            BOOST_CHECK_CLOSE(small[i].vol, m.marketVol(fourMonths, strikes[i]), 1.0e-12);
            BOOST_CHECK_SMALL(small[i].atm - large[i].atm, 5.0e-3);
            for (Size j = 0; j < 2; ++j) {
                BOOST_CHECK_SMALL(small[i].riskReversals[j] - large[i].riskReversals[j], 5.0e-3);
                BOOST_CHECK_SMALL(small[i].butterflies[j] - large[i].butterflies[j], 5.0e-3);
            }
        }
        // one strike as many
        const auto one = m.localSmileSensitivities(fourMonths, strikes[1]);
        const auto all = m.localSmileSensitivities(fourMonths, strikes);
        BOOST_CHECK_EQUAL(one.atm, all[1].atm);
        BOOST_CHECK_EQUAL(one.butterflies[1], all[1].butterflies[1]);
        BOOST_CHECK_THROW(m.localSmileSensitivities(fourMonths, strikes[1], 0.0), Error);
        BOOST_CHECK_THROW(m.localSmileSensitivities(fourMonths, strikes[1], 0.0, refit), Error);

        // at the 3M pillar the smile is the pillar's, so its quotes are the
        // pillar's quotes, refitted (SABR doesn't fit them exactly)
        const Size pillar = 5;
        const Date& threeMonths = m.pillars()[pillar];
        const std::vector<Real> k3 = quotedStrikes(m, threeMonths);
        const auto local = m.localSmileSensitivities(threeMonths, k3);
        const Real d = 1.0e-3;
        FxVolQuotes atmUp = m.quotes(), atmDown = m.quotes(), rrUp = m.quotes(),
                    rrDown = m.quotes();
        atmUp.atms[pillar] += d;
        atmDown.atms[pillar] -= d;
        rrUp.riskReversals[pillar][0] += d;
        rrDown.riskReversals[pillar][0] -= d;
        const FxPairMarket mAtmUp = m.withQuotes(atmUp), mAtmDown = m.withQuotes(atmDown),
                           mRrUp = m.withQuotes(rrUp), mRrDown = m.withQuotes(rrDown);
        for (Size i = 0; i < k3.size(); ++i) {
            BOOST_TEST_INFO("3M strike " << k3[i]);
            BOOST_CHECK_SMALL(local[i].atm - (mAtmUp.marketVol(threeMonths, k3[i]) -
                                              mAtmDown.marketVol(threeMonths, k3[i])) /
                                                 (2.0 * d),
                              2.0e-3);
            BOOST_CHECK_SMALL(local[i].riskReversals[0] - (mRrUp.marketVol(threeMonths, k3[i]) -
                                                           mRrDown.marketVol(threeMonths, k3[i])) /
                                                              (2.0 * d),
                              5.0e-3);
        }
    }

    // USD/ZAR with SVI, which fits its five quotes exactly: each quote moves
    // the vols only at its own strikes, where the smile-strangle vols are
    // ATM + BF -/+ RR/2 (up to the move of the strike with the smile)
    {
        const FxPairMarket m = usdzarMar2020(FxVolSurfaceConfig(FxSmileModel::Svi)).market;
        Settings::instance().evaluationDate() = m.asOf();
        const Date fourMonths = fxExpiryDate(m.asOf(), 4 * Months, m.conventions().settlement());
        const std::vector<Real> k = quotedStrikes(m, fourMonths);  // 10P 25P ATM 25C 10C
        const auto s = m.localSmileSensitivities(fourMonths, k);
        const Real tol = 1.0e-3;
        // other deltas' quotes have no effect at these strikes
        for (Size i : {Size(1), Size(3)}) {  // 25-delta strikes
            BOOST_CHECK_SMALL(s[i].riskReversals[1], tol);
            BOOST_CHECK_SMALL(s[i].butterflies[1], tol);
        }
        for (Size i : {Size(0), Size(4)}) {  // 10-delta strikes
            BOOST_CHECK_SMALL(s[i].riskReversals[0], tol);
            BOOST_CHECK_SMALL(s[i].butterflies[0], tol);
        }
        for (Size j = 0; j < 2; ++j) {  // the ATM strike
            BOOST_CHECK_SMALL(s[2].riskReversals[j], tol);
            BOOST_CHECK_SMALL(s[2].butterflies[j], tol);
        }
        // and their own move the vol as ATM + BF -/+ RR/2 does
        const Real r = 2.0e-3;
        BOOST_CHECK_SMALL(s[1].butterflies[0] / s[1].atm - 1.0, r);
        BOOST_CHECK_SMALL(s[1].riskReversals[0] / s[1].atm + 0.5, r);
        BOOST_CHECK_SMALL(s[3].butterflies[0] / s[3].atm - 1.0, r);
        BOOST_CHECK_SMALL(s[3].riskReversals[0] / s[3].atm - 0.5, r);
        BOOST_CHECK_SMALL(s[0].butterflies[1] / s[0].atm - 1.0, r);
        BOOST_CHECK_SMALL(s[4].riskReversals[1] / s[4].atm - 0.5, r);
    }
}

BOOST_AUTO_TEST_CASE(testImplicitSmileSensitivities) {
    BOOST_TEST_MESSAGE("Testing the implicit-function sensitivities of a smile to its quotes...");

    // The fit's linear response is the limit of the refits' central
    // differences as the bump goes to zero; the refits' error is of the
    // bump's square, so Richardson extrapolation of two refits converges
    // to it much faster than either.  USD/ZAR with SVI is close to its
    // wing-slope constraint, where a 1e-3 refit is off by 0.37 (vol per
    // vol) in the 25-delta butterfly at 0.85 F: the reason the implicit
    // function is the default.  Measured differences from the
    // extrapolated refits are below 3e-5 (vol per vol) in every case.
    struct Case {
        std::string name;
        FxPairMarket market;
        Real tolerance;
    };
    const std::vector<Case> cases = {
        {"EUR/USD SABR", eurusdJan2024(FxVolSurfaceConfig(FxSmileModel::Sabr)).market, 2.0e-4},
        {"USD/ZAR SVI", usdzarMar2020(FxVolSurfaceConfig(FxSmileModel::Svi)).market, 2.0e-4},
        {"USD/ZAR quadratic", usdzarMar2020(FxVolSurfaceConfig(FxSmileModel::Quadratic)).market,
         2.0e-4},
        {"USD/ZAR sticky-delta costs",
         usdzarMar2020(FxVolSurfaceConfig(FxSmileModel::CostStickyDelta)).market, 2.0e-4}};
    const auto refit = FxSmileSensitivityMethod::Refit;
    for (const auto& c : cases) {
        const FxPairMarket& m = c.market;
        Settings::instance().evaluationDate() = m.asOf();
        const Date expiry = fxExpiryDate(m.asOf(), 4 * Months, m.conventions().settlement());
        const Real f = m.forward(expiry);
        std::vector<Real> strikes;
        for (Real x : {0.85, 0.93, 0.97, 1.0, 1.03, 1.08, 1.18})
            strikes.push_back(x * f);
        const auto implicit = m.localSmileSensitivities(expiry, strikes);
        const Real h = 2.0e-4;
        const auto coarse = m.localSmileSensitivities(expiry, strikes, h, refit);
        const auto fine = m.localSmileSensitivities(expiry, strikes, h / 2.0, refit);
        auto extrapolated = [](Real coarse, Real fine) { return (4.0 * fine - coarse) / 3.0; };
        for (Size i = 0; i < strikes.size(); ++i) {
            BOOST_TEST_INFO(c.name << ", strike " << strikes[i] / f << " F");
            BOOST_CHECK_EQUAL(implicit[i].vol, fine[i].vol);
            BOOST_CHECK_SMALL(implicit[i].atm - extrapolated(coarse[i].atm, fine[i].atm),
                              c.tolerance);
            for (Size j = 0; j < 2; ++j) {
                BOOST_CHECK_SMALL(implicit[i].riskReversals[j] -
                                      extrapolated(coarse[i].riskReversals[j],
                                                   fine[i].riskReversals[j]),
                                  c.tolerance);
                BOOST_CHECK_SMALL(implicit[i].butterflies[j] -
                                      extrapolated(coarse[i].butterflies[j],
                                                   fine[i].butterflies[j]),
                                  c.tolerance);
            }
        }
    }

    // the section: its smile is restored, and the moved quotes are checked
    {
        const FxPairMarket m = usdzarMar2020(FxVolSurfaceConfig(FxSmileModel::Svi)).market;
        Settings::instance().evaluationDate() = m.asOf();
        const Date expiry = fxExpiryDate(m.asOf(), 4 * Months, m.conventions().settlement());
        const FxExpiryQuotes q = m.expiryQuotes(expiry);
        const auto smile = m.smileSection(expiry, q);
        BOOST_CHECK(smile->hasFitSensitivities());
        const Real k = 0.9 * m.forward(expiry), vol = smile->volByStrike(k);
        auto rrBf = [&](Volatility atm) {
            std::vector<Handle<Quote>> rr, bf;
            for (Size j = 0; j < 2; ++j) {
                rr.push_back(makeQuoteHandle(q.riskReversals[j]));
                bf.push_back(makeQuoteHandle(q.butterflies[j]));
            }
            return ext::make_shared<FxRrBfQuotes>(makeQuoteHandle(atm), rr, bf, m.quotes().deltas,
                                                  FxRrBfQuotes::SmileStrangle);
        };
        const Real d = 1.0e-4;
        const Matrix s = smile->fitSensitivities({k}, {rrBf(q.atm + d)}, {rrBf(q.atm - d)}, d);
        BOOST_CHECK_EQUAL(s.rows(), Size(1));
        BOOST_CHECK_EQUAL(s.columns(), Size(1));
        BOOST_CHECK_EQUAL(smile->volByStrike(k), vol);
        BOOST_CHECK_THROW(smile->fitSensitivities({k}, {rrBf(q.atm + d)}, {}, d), Error);
        BOOST_CHECK_THROW(smile->fitSensitivities({k}, {rrBf(q.atm + d)}, {rrBf(q.atm)}, 0.0),
                          Error);
        // quotes giving other targets: delta-vol quotes, only three
        std::vector<Handle<DeltaVolQuote>> three;
        for (Real delta : {-0.25, 0.25})
            three.push_back(Handle<DeltaVolQuote>(ext::make_shared<DeltaVolQuote>(
                delta, makeQuoteHandle(q.atm), smile->exerciseTime(), smile->deltaType())));
        three.push_back(Handle<DeltaVolQuote>(
            ext::make_shared<DeltaVolQuote>(makeQuoteHandle(q.atm), smile->deltaType(),
                                            smile->exerciseTime(), smile->atmType())));
        const auto other = ext::make_shared<FxDeltaVolQuotes>(three);
        BOOST_CHECK_THROW(smile->fitSensitivities({k}, {other}, {other}, d), Error);
        BOOST_CHECK_EQUAL(smile->volByStrike(k), vol);
    }

    // the flat cost model's closed-form fit has no fit sensitivities
    {
        const FxPairMarket m =
            usdzarMar2020(FxVolSurfaceConfig(FxSmileModel::CostFlatDynamics)).market;
        Settings::instance().evaluationDate() = m.asOf();
        const Date expiry = fxExpiryDate(m.asOf(), 4 * Months, m.conventions().settlement());
        BOOST_CHECK(!m.smileSection(expiry, m.expiryQuotes(expiry))->hasFitSensitivities());
        const Real k = m.forward(expiry);
        BOOST_CHECK_THROW(m.localSmileSensitivities(expiry, k), Error);
        BOOST_CHECK_NO_THROW(m.localSmileSensitivities(expiry, k, 1.0e-3, refit));
    }
}

BOOST_AUTO_TEST_CASE(testMarketChangesMeasureWhatTheyApply) {
    BOOST_TEST_MESSAGE("Testing that FX market changes measure the sizes they apply...");

    const FxPairMarket market = eurusdJan2024().market;
    const auto changes =
        fxBucketedChanges(market, ext::make_shared<FxStickyDeltaDynamics>());
    BOOST_REQUIRE_EQUAL(changes.size(), 2 + 5 * market.pillars().size() + 2);
    BOOST_CHECK_EQUAL(changes.front()->name(), "roll");
    BOOST_CHECK_EQUAL(changes[1]->name(), "spot (sticky delta)");
    BOOST_CHECK_EQUAL(changes.back()->name(), "foreign rate");
    BOOST_CHECK(!changes.front()->isDifferentiable());

    // each change measures its own size, and the others see none of it
    for (Size i = 0; i < changes.size(); ++i) {
        const Real size = changes[i]->isDifferentiable() ? 3.7 * changes[i]->step() : 1.0;
        const FxPairMarket moved = changes[i]->applied(market, size);
        for (Size j = 0; j < changes.size(); ++j) {
            BOOST_TEST_INFO(changes[i]->name() << " applied, " << changes[j]->name()
                                               << " measured");
            const Real m = changes[j]->measured(market, moved);
            if (i == j)
                BOOST_CHECK_SMALL(m - size, 1.0e-12 * std::max(1.0, size));
            else if (i != 0) // the roll moves spot along the forward, and the curves' dates
                BOOST_CHECK_SMALL(m, 1.0e-12);
        }
    }

    // the roll is FxPairMarket::rolled() to the next business day, and the
    // standard changes are the roll, spot, ATM, RR, BF and the two rates
    const Date next = market.conventions().settlement().calendar().advance(market.asOf(), 1, Days);
    const FxPairMarket rolled = changes.front()->applied(market, 1.0);
    BOOST_CHECK_EQUAL(rolled.asOf(), next);
    BOOST_CHECK_EQUAL(rolled.spot(), market.rolled(next).spot());
    BOOST_CHECK(rolled.quotes().atms == market.rolled(next).quotes().atms);
    BOOST_CHECK_EQUAL(changes.front()->applied(market, 0.0).asOf(), market.asOf());
    BOOST_CHECK_THROW(changes.front()->applied(market, 0.5), Error);
    const auto standard = fxStandardChanges(market, ext::make_shared<FxStickyStrikeDynamics>());
    std::vector<std::string> names;
    for (const auto& c : standard)
        names.push_back(c->name());
    const std::vector<std::string> expected = {
        "roll",          "spot (sticky strike)", "parallel ATM", "risk reversals",
        "butterflies",   "domestic rate",        "foreign rate"};
    BOOST_CHECK_EQUAL_COLLECTIONS(names.begin(), names.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(testSurfaceDynamicsGlobalFormIsTheLocalOne) {
    BOOST_TEST_MESSAGE("Testing that the surface dynamics move the market as their local form...");

    // At a pillar the surface rebuilt from the moved quotes moves as the
    // local form, up to how closely the smile model fits its quotes: SVI
    // fits the five points exactly, SABR by least squares, so its refits
    // leak some of the quotes' move (about 1e-3 at 25 delta, against a
    // sticky-delta alpha of 0.05 to 0.08).  Sticky delta holds the quotes:
    // exact in moneyness, so to second order the local form with convexity.
    const Real h = 1.0e-3;
    for (FxSmileModel model : {FxSmileModel::Svi, FxSmileModel::Sabr}) {
        const FxPairMarket market = eurusdJan2024(FxVolSurfaceConfig(model)).market;
        std::vector<ext::shared_ptr<FxSurfaceDynamics>> dynamics = {
            ext::make_shared<FxStickyStrikeDynamics>(),
            ext::make_shared<FxStickyDeltaDynamics>(true),
            ext::make_shared<FxSkewStickinessDynamics>(1.5)};
        if (model == FxSmileModel::Sabr)
            dynamics.push_back(ext::make_shared<FxModelImpliedDynamics>());
        for (const auto& d : dynamics) {
            // no move, no change of the quotes
            const FxVolQuotes same = d->marketAfter(market, market.spot()).quotes();
            for (Size i = 0; i < market.pillars().size(); ++i) {
                BOOST_CHECK_SMALL(same.atms[i] - market.quotes().atms[i], 1.0e-12);
                BOOST_CHECK_SMALL(same.riskReversals[i][0] - market.quotes().riskReversals[i][0],
                                  1.0e-12);
                BOOST_CHECK_SMALL(same.butterflies[i][1] - market.quotes().butterflies[i][1],
                                  1.0e-12);
            }
            const FxPairMarket up = d->marketAfter(market, market.spot() * (1.0 + h));
            const FxPairMarket down = d->marketAfter(market, market.spot() * (1.0 - h));
            const bool stickyDelta = ext::dynamic_pointer_cast<FxStickyDeltaDynamics>(d) != nullptr;
            const Real tolerance =
                stickyDelta || model == FxSmileModel::Svi ? 5.0e-5 : 1.0e-3;
            // the 1M and 3M pillars
            for (Size i : {Size(3), Size(5)}) {
                const Date expiry = market.pillars()[i];
                const auto section = market.smileSection(expiry, market.expiryQuotes(expiry));
                const Real F = market.forward(expiry);
                auto rho = [&](const FxPairMarket& m, Real k) {
                    return std::sqrt(m.volSurface()->blackVariance(expiry, k, true));
                };
                // about the 25-delta put, ATM and the 25-delta call
                const Real stdDev = rho(market, F);
                for (Real m : {std::exp(0.7 * stdDev), 1.0, std::exp(-0.6 * stdDev)}) {
                    const Real K = m * F;
                    const Real alpha = d->volForwardSensitivity(*section, K);
                    const Real a = (rho(up, K) - rho(down, K)) / (2.0 * h);
                    BOOST_TEST_INFO(model << " " << d->name() << " " << market.quotes().tenors[i]
                                          << " K/F " << m);
                    BOOST_CHECK_SMALL(a - alpha, tolerance);
                    if (stickyDelta) {
                        const Real kappa = d->volForwardConvexity(*section, K);
                        const Real c =
                            (rho(up, K) - 2.0 * rho(market, K) + rho(down, K)) / (2.0 * h * h);
                        BOOST_CHECK_SMALL(c - kappa, 2.0e-3);
                    }
                }
            }
        }
    }
}


namespace {

    // the changes along which FxVanillaBumpRisk takes its greeks, by its bumps
    std::vector<ext::shared_ptr<FxMarketChange>>
    bumpRiskChanges(const FxPairMarket& market,
                    const ext::shared_ptr<FxSurfaceDynamics>& dynamics,
                    Real spotBump = 0.001,
                    Real volBump = 0.01,
                    Real rrBump = 0.001,
                    Real bfBump = 0.001) {
        return {ext::make_shared<FxRollChange>(),
                ext::make_shared<FxSpotChange>(dynamics, spotBump),
                ext::make_shared<FxVolQuoteChange>(fxParallelAtmShift(market), volBump),
                ext::make_shared<FxVolQuoteChange>(fxRiskReversalShift(market), rrBump),
                ext::make_shared<FxVolQuoteChange>(fxButterflyShift(market), bfBump)};
    }

    FxVanillaGreeks engineGreeks(const FxRiskEngine& engine,
                                 const FxPositionPricer& pricer,
                                 const Date& expiry) {
        return fxVanillaGreeks(engine.sensitivities(pricer, fxVanillaCrossTerms(engine.names())),
                               engine.market(), expiry);
    }

    struct GreekField {
        const char* name;
        Real FxVanillaGreeks::*field;
    };

    const std::vector<GreekField>& greekFields() {
        static const std::vector<GreekField> fields = {
            {"npv", &FxVanillaGreeks::npv},         {"spotDelta", &FxVanillaGreeks::spotDelta},
            {"fwdDelta", &FxVanillaGreeks::fwdDelta}, {"spotGamma", &FxVanillaGreeks::spotGamma},
            {"fwdGamma", &FxVanillaGreeks::fwdGamma}, {"theta", &FxVanillaGreeks::theta},
            {"vega", &FxVanillaGreeks::vega},       {"rega", &FxVanillaGreeks::rega},
            {"sega", &FxVanillaGreeks::sega},       {"vanna", &FxVanillaGreeks::vanna},
            {"navva", &FxVanillaGreeks::navva},     {"volga", &FxVanillaGreeks::volga}};
        return fields;
    }

    // |a - b| within a relative tolerance of the larger, or an absolute floor
    void checkGreek(const std::string& what, Real a, Real b, Real relTol, Real absTol) {
        const Real err = std::fabs(a - b);
        if (err > std::max(relTol * std::max(std::fabs(a), std::fabs(b)), absTol))
            BOOST_ERROR(what << ": " << a << " vs " << b << ", error " << err);
    }

    void checkGreeks(const std::string& what,
                     const FxVanillaGreeks& a,
                     const FxVanillaGreeks& b,
                     Real relTol,
                     Real absTol) {
        for (const auto& f : greekFields())
            checkGreek(what + " " + f.name, a.*(f.field), b.*(f.field), relTol, absTol);
        checkGreek(what + " PA spotDelta", a.premiumAdjusted.spotDelta,
                   b.premiumAdjusted.spotDelta, relTol, absTol);
        checkGreek(what + " PA spotGamma", a.premiumAdjusted.spotGamma,
                   b.premiumAdjusted.spotGamma, relTol, absTol);
        checkGreek(what + " PA vanna", a.premiumAdjusted.vanna, b.premiumAdjusted.vanna, relTol,
                   absTol);
    }

    // a pricer counting the markets it is asked to price
    class CountingPricer : public FxPositionPricer {
      public:
        explicit CountingPricer(ext::shared_ptr<FxPositionPricer> p) : p_(std::move(p)) {}
        Real value(const FxPairMarket& m) const override {
            ++calls;
            return p_->value(m);
        }
        std::vector<FxBlackTerms> blackTerms() const override { return p_->blackTerms(); }
        mutable int calls = 0;

      private:
        ext::shared_ptr<FxPositionPricer> p_;
    };

}

BOOST_AUTO_TEST_CASE(testRiskEngineReproducesBumpRisk) {
    BOOST_TEST_MESSAGE("Testing the FX risk engine against FxVanillaBumpRisk...");

    // with the same bumps, bumping along the changes is bumping the
    // markets FxVanillaBumpRisk bumps, in the same order: the same numbers
    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Real notional = 1.0e6;
    const Real F = mkt.surface->fwd(mkt.expiry3M);
    const FxRiskEngine engine(market,
                              bumpRiskChanges(market, ext::make_shared<FxStickyDeltaDynamics>()),
                              FxRiskEngine::Bumped);
    for (Real moneyness : {0.97, 1.0, 1.03}) {
        const Option::Type type = moneyness < 1.0 ? Option::Put : Option::Call;
        const VanillaOption option(ext::make_shared<PlainVanillaPayoff>(type, moneyness * F),
                                   ext::make_shared<EuropeanExercise>(mkt.expiry3M));
        const FxVanillaGreeks before =
            FxVanillaBumpRisk(ext::make_shared<VanillaOption>(option), market, notional)
                .calculate(FxGreekModel::StickyDelta);
        const FxVanillaGreeks after =
            engineGreeks(engine, FxBlackVanillaPricer(option, notional), mkt.expiry3M);
        std::ostringstream what;
        what << "European " << moneyness << " F";
        checkGreeks(what.str(), after, before, 1.0e-7, 1.0e-6);
    }

    // with early exercise, local vol on the base market's grid
    const VanillaOption american(ext::make_shared<PlainVanillaPayoff>(Option::Put, F),
                                 ext::make_shared<AmericanExercise>(mkt.today, mkt.expiry3M));
    const FxVanillaGreeks before =
        FxVanillaBumpRisk(ext::make_shared<VanillaOption>(american), market, notional, 0.001,
                          0.01, 0.001, 0.001, 50, 50)
            .calculate(FxGreekModel::StickyDelta);
    const FxLocalVolVanillaPricer pricer(american, market, notional, 50, 50);
    const FxVanillaGreeks after = engineGreeks(engine, pricer, mkt.expiry3M);
    // the same markets, but their spots S(1 + h) and S + Sh differ in the
    // last bit, and local vol moves with that by about 5e-6 of the value:
    // its smile refit lands elsewhere within its tolerance, and Dupire
    // differentiates the difference.  The second differences in spot
    // divide that by the step squared.
    for (Real FxVanillaGreeks::*f : {&FxVanillaGreeks::npv, &FxVanillaGreeks::theta,
                                     &FxVanillaGreeks::vega, &FxVanillaGreeks::rega,
                                     &FxVanillaGreeks::sega, &FxVanillaGreeks::volga})
        checkGreek("American", after.*f, before.*f, 1.0e-7, 1.0e-6);
    checkGreek("American spotDelta", after.spotDelta, before.spotDelta, 2.0e-4, 0.0);
    checkGreek("American spotGamma", after.spotGamma, before.spotGamma, 2.0e-2, 0.0);
    checkGreek("American vanna", after.vanna, before.vanna, 3.0e-2, 0.0);
    // no analytic derivatives without Black
    BOOST_CHECK_THROW(FxRiskEngine(market, engine.changes(), FxRiskEngine::Analytic)
                          .sensitivities(pricer),
                      Error);
}

BOOST_AUTO_TEST_CASE(testRiskEngineAnalyticAgreesWithBumping) {
    BOOST_TEST_MESSAGE("Testing the FX risk engine's analytic derivatives...");

    // the chain rule through the Black inputs: the same derivatives as
    // bumping to the order of the steps squared, without repricing
    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Real F = mkt.surface->fwd(mkt.expiry3M);
    const auto changes = fxStandardChanges(market, ext::make_shared<FxStickyDeltaDynamics>());
    const FxRiskEngine analytic(market, changes), bumped(market, changes, FxRiskEngine::Bumped);
    std::vector<std::pair<Size, Size>> cross;
    for (Size i = 1; i < changes.size(); ++i)
        for (Size j = 1; j < changes.size(); ++j)
            if (i != j)
                cross.emplace_back(i, j);
    for (Real moneyness : {0.95, 1.0, 1.05}) {
        const Option::Type type = moneyness < 1.0 ? Option::Put : Option::Call;
        const CountingPricer pricer(ext::make_shared<FxBlackVanillaPricer>(
            type, moneyness * F, mkt.expiry6M, moneyness < 1.0 ? -2.0e6 : 1.0e6));
        const FxSensitivities a = analytic.sensitivities(pricer, cross);
        // priced only after the roll, a finite change
        BOOST_CHECK_EQUAL(pricer.calls, 1);
        const FxSensitivities b = bumped.sensitivities(pricer, cross);
        BOOST_CHECK_CLOSE(a.value, b.value, 1.0e-10);
        const Real scale = std::fabs(a.value);
        for (Size i = 0; i < changes.size(); ++i) {
            const Real h = changes[i]->step();
            BOOST_TEST_MESSAGE("  " << moneyness << " F, " << a.names[i] << ": " << a.first[i]
                                    << " vs " << b.first[i] << "; " << a.second[i][i] << " vs "
                                    << b.second[i][i]);
            checkGreek(a.names[i], a.first[i], b.first[i], 1.0e-4, 1.0e-6 * scale / h);
            if (changes[i]->isDifferentiable())
                checkGreek(a.names[i] + " second", a.second[i][i], b.second[i][i], 1.0e-3,
                           1.0e-5 * scale / (h * h));
            else
                BOOST_CHECK(a.second[i][i] == Null<Real>());
        }
        for (const auto& p : cross) {
            const Size i = p.first, j = p.second;
            const Real h = changes[i]->step() * changes[j]->step();
            checkGreek(a.names[i] + " x " + a.names[j], a.second[i][j], b.second[i][j], 1.0e-3,
                       1.0e-5 * scale / h);
        }
    }
    // no cross term with the roll
    const FxBlackVanillaPricer pricer(Option::Call, F, mkt.expiry3M);
    BOOST_CHECK_THROW(analytic.sensitivities(pricer, {{0, 1}}), Error);
    // a pair is ordered: the other order is another cross term
    const FxSensitivities once = analytic.sensitivities(pricer, {{1, 2}, {1, 2}});
    BOOST_CHECK(once.second[1][2] != Null<Real>());
    BOOST_CHECK(once.second[2][1] == Null<Real>());
    BOOST_CHECK(once.second[1][3] == Null<Real>());
}

BOOST_AUTO_TEST_CASE(testRiskEngineGreekModelsAsDynamics) {
    BOOST_TEST_MESSAGE("Testing the FX greek models as spot changes and pricers...");

    // the greek models are spot changes (sticky strike, Bartlett) and a
    // pricer (frozen local vol, with the quotes held as spot moves)
    FxMarket mkt;
    const FxPairMarket market = mkt.pairMarket();
    const Real notional = 1.0e6;
    const Real F = mkt.surface->fwd(mkt.expiry3M);
    auto engine = [&](const ext::shared_ptr<FxSurfaceDynamics>& d) {
        return FxRiskEngine(market, bumpRiskChanges(market, d), FxRiskEngine::Bumped);
    };
    const FxRiskEngine stickyStrike = engine(ext::make_shared<FxStickyStrikeDynamics>()),
                       bartlett = engine(ext::make_shared<FxModelImpliedDynamics>()),
                       stickyDelta = engine(ext::make_shared<FxStickyDeltaDynamics>());
    for (Real moneyness : {0.97, 1.0, 1.03}) {
        const Option::Type type = moneyness < 1.0 ? Option::Put : Option::Call;
        const VanillaOption option(ext::make_shared<PlainVanillaPayoff>(type, moneyness * F),
                                   ext::make_shared<EuropeanExercise>(mkt.expiry3M));
        const FxVanillaBumpRisk risk(ext::make_shared<VanillaOption>(option), market, notional);
        const FxBlackVanillaPricer black(option, notional);

        const FxVanillaGreeks ss = risk.calculate(FxGreekModel::StickyStrike),
                              ssNew = engineGreeks(stickyStrike, black, mkt.expiry3M);
        const FxVanillaGreeks bl = risk.calculate(FxGreekModel::Bartlett),
                              blNew = engineGreeks(bartlett, black, mkt.expiry3M);
        const FxFrozenLocalVolVanillaPricer frozen(option, market, notional);
        const FxVanillaGreeks lv = risk.calculate(FxGreekModel::FrozenLocalVol),
                              lvNew = engineGreeks(stickyDelta, frozen, mkt.expiry3M);
        BOOST_TEST_MESSAGE("  " << moneyness << " F delta: sticky strike " << ssNew.spotDelta
                                << " vs " << ss.spotDelta << ", Bartlett " << blNew.spotDelta
                                << " vs " << bl.spotDelta << ", frozen LV " << lvNew.spotDelta
                                << " vs " << lv.spotDelta);
        BOOST_TEST_MESSAGE("  " << moneyness << " F gamma: sticky strike " << ssNew.spotGamma
                                << " vs " << ss.spotGamma << ", Bartlett " << blNew.spotGamma
                                << " vs " << bl.spotGamma << ", frozen LV " << lvNew.spotGamma
                                << " vs " << lv.spotGamma);
        BOOST_TEST_MESSAGE("  " << moneyness << " F vanna: sticky strike " << ssNew.vanna
                                << " vs " << ss.vanna << ", Bartlett " << blNew.vanna << " vs "
                                << bl.vanna << ", frozen LV " << lvNew.vanna << " vs " << lv.vanna);
        BOOST_TEST_MESSAGE("  " << moneyness << " F navva/(0.01 S): sticky strike "
                                << ssNew.navva / (0.01 * market.spot()) << ", Bartlett "
                                << blNew.navva / (0.01 * market.spot()) << ", frozen LV "
                                << lvNew.navva / (0.01 * market.spot()));
        // the greeks at fixed spot are the smile's in every model
        BOOST_CHECK_CLOSE(ssNew.vega, ss.vega, 1.0e-6);
        BOOST_CHECK_CLOSE(blNew.theta, bl.theta, 1.0e-6);

        // the old models move the vol at the strike by the local form of
        // the dynamics; the spot changes move the quotes so that the vol
        // read off the refitted smile moves so (FxSurfaceDynamics::
        // marketAfter()), which the SABR smile follows to about 1e-3 of
        // the slope for sticky strike and closer for its own Bartlett
        BOOST_CHECK_CLOSE(ssNew.spotDelta, ss.spotDelta, 0.5);
        BOOST_CHECK_CLOSE(ssNew.spotGamma, ss.spotGamma, 2.5);
        checkGreek("sticky strike vanna", ssNew.vanna, ss.vanna, 0.01, 100.0);
        BOOST_CHECK_CLOSE(blNew.spotDelta, bl.spotDelta, 0.02);
        BOOST_CHECK_CLOSE(blNew.spotGamma, bl.spotGamma, 1.5);
        BOOST_CHECK_CLOSE(blNew.vanna, bl.vanna, 0.5);
        // frozen local vol: spot bumped on the grid, where the old model
        // read delta and gamma off the solver's solution
        BOOST_CHECK_CLOSE(lvNew.spotDelta, lv.spotDelta, 0.2);
        BOOST_CHECK_CLOSE(lvNew.spotGamma, lv.spotGamma, 1.0);
        BOOST_CHECK_CLOSE(lvNew.vanna, lv.vanna, 1.5);

        // with the quotes held as spot moves, moving spot and moving vol
        // commute, and navva is vanna in other units; with the quotes
        // moving, the vega of a spot-moved market is another derivative
        // than the delta of a vol-shifted one
        BOOST_CHECK_CLOSE(lvNew.navva, 0.01 * market.spot() * lvNew.vanna, 1.0e-8);
        BOOST_CHECK_GT(std::fabs(blNew.navva - 0.01 * market.spot() * blNew.vanna),
                       0.01 * std::fabs(blNew.navva));
    }
}


namespace {

    void printPnlExplain(const std::string& what, const FxPnlExplain& e) {
        std::ostringstream out;
        out << what << ": total " << e.total() << ", residual " << e.residual() << " (expansion "
            << e.expansionResidual() << ", unspanned " << e.unspannedResidual() << ")";
        for (Size i = 0; i < e.names.size(); ++i)
            out << "\n    " << e.names[i] << ": size " << e.sizes[i] << ", first "
                << e.firstOrder[i] << ", second " << e.secondOrder[i];
        for (Size i = 0; i < e.names.size(); ++i)
            for (Size j = i + 1; j < e.names.size(); ++j)
                if (e.cross[i][j] != 0.0)
                    out << "\n    " << e.names[i] << " x " << e.names[j] << ": " << e.cross[i][j];
        BOOST_TEST_MESSAGE(out.str());
    }

}

BOOST_AUTO_TEST_CASE(testPnlExplainAlongMarketChanges) {
    BOOST_TEST_MESSAGE("Testing the FX P&L explain along market changes...");

    ExplainMarket data;
    Settings::instance().evaluationDate() = data.today;
    const FxPairMarket today = data.market();
    const Date next(3, January, 2024);
    const Date expiry = today.pillars()[2] - 5; // between the 1M and 3M pillars
    const FxPairMarket rolled = FxRollChange().applied(today, 1.0);
    BOOST_CHECK_EQUAL(rolled.asOf(), next);

    // a market move: spot, rates and every quote
    FxVolQuotes q = rolled.quotes();
    for (Size i = 0; i < q.atms.size(); ++i) {
        q.atms[i] += 0.0020;
        for (Size j = 0; j < 2; ++j) {
            q.riskReversals[i][j] -= 0.0010;
            q.butterflies[i][j] += 0.0005;
        }
    }
    const FxPairMarket moved = data.market(next, 1.0850 * 1.004, 0.0405, 0.0520).withQuotes(q);

    const FxRiskEngine stickyDelta(
        today, fxStandardChanges(today, ext::make_shared<FxStickyDeltaDynamics>()));
    const FxRiskEngine bartlett(
        today, fxStandardChanges(today, ext::make_shared<FxModelImpliedDynamics>()));
    const FxRiskEngine stickyDeltaBucketed(
        today, fxBucketedChanges(today, ext::make_shared<FxStickyDeltaDynamics>()));
    const FxRiskEngine bartlettBucketed(
        today, fxBucketedChanges(today, ext::make_shared<FxModelImpliedDynamics>()));
    const Size roll = 0, spot = 1, atm = 2, rr = 3, bf = 4;

    for (Real moneyness : {0.97, 1.0, 1.03}) {
        const Option::Type type = moneyness < 1.0 ? Option::Put : Option::Call;
        const FxBlackVanillaPricer pricer(type, moneyness * 1.0850, expiry, 1.0e6);
        std::ostringstream what;
        what << moneyness << " F " << type;

        // no move but the roll: theta is the P&L, the rest is nothing
        const FxPnlExplain still = fxPnlExplain(stickyDelta, pricer, rolled);
        printPnlExplain(what.str() + ", no move", still);
        BOOST_CHECK_EQUAL(still.sizes[roll], 1.0);
        for (Size i = 1; i < still.sizes.size(); ++i)
            BOOST_CHECK_SMALL(still.sizes[i], 1.0e-12);
        BOOST_CHECK_CLOSE(still.firstOrder[roll], still.total(), 1.0e-10);
        BOOST_CHECK_SMALL(still.residual(), 1.0e-8);

        // a move: the walk measures the move, and the expansion explains it
        const FxPnlExplain sd = fxPnlExplain(stickyDelta, pricer, moved);
        printPnlExplain(what.str() + ", sticky delta", sd);
        BOOST_CHECK_CLOSE(sd.sizes[spot], moved.spot() / rolled.spot() - 1.0, 1.0e-10);
        // sticky delta holds the quotes: the quote changes are the whole move
        BOOST_CHECK_CLOSE(sd.sizes[atm], 0.0020, 1.0e-8);
        BOOST_CHECK_SMALL(sd.expansionResidual(), 0.02 * std::fabs(sd.total()));
        // the move's RRs and BFs moved by the same amount at every tenor,
        // the RR and BF changes by sqrt(T_1M/T): part of it is unspanned,
        // which one change per quote spans
        const FxPnlExplain sdBucketed = fxPnlExplain(stickyDeltaBucketed, pricer, moved);
        BOOST_CHECK_SMALL(sdBucketed.unspannedResidual(), 1.0e-3 * std::fabs(sd.total()));
        BOOST_CHECK_SMALL(sdBucketed.residual(), 0.02 * std::fabs(sd.total()));
        BOOST_CHECK_CLOSE(sd.startValue, pricer.value(today), 1.0e-12);

        // the cross term of spot before the ATM vol is navva's (see fxPnlExplain())
        const FxSensitivities s = stickyDelta.sensitivities(pricer, {{atm, spot}});
        BOOST_CHECK_CLOSE(sd.cross[spot][atm], s.second[atm][spot] * sd.sizes[spot] * sd.sizes[atm],
                          1.0e-10);
        BOOST_CHECK_EQUAL(sd.cross[atm][spot], 0.0);
        BOOST_CHECK_EQUAL(sd.cross[rr][bf], 0.0); // not asked for

        // Bartlett moves the quotes with spot: the same total, the vol
        // lines only what the dynamics did not expect
        const FxPnlExplain bl = fxPnlExplain(bartlett, pricer, moved);
        printPnlExplain(what.str() + ", Bartlett", bl);
        BOOST_CHECK_CLOSE(bl.total(), sd.total(), 1.0e-10);
        BOOST_CHECK_EQUAL(bl.sizes[spot], sd.sizes[spot]);
        BOOST_CHECK_GT(std::fabs(bl.sizes[atm] - sd.sizes[atm]), 1.0e-5);
        BOOST_CHECK_SMALL(bl.expansionResidual(), 0.02 * std::fabs(bl.total()));
        // ...but it moves each pillar and delta by its own amount, so the
        // rest of the quotes' move is not parallel, and the parallel ATM,
        // RR and BF changes leave part of it to the unspanned residual;
        // one change per quote spans it
        const FxPnlExplain bucketed = fxPnlExplain(bartlettBucketed, pricer, moved);
        printPnlExplain(what.str() + ", Bartlett bucketed", bucketed);
        BOOST_CHECK_CLOSE(bucketed.total(), sd.total(), 1.0e-10);
        BOOST_CHECK_SMALL(bucketed.unspannedResidual(), 1.0e-3 * std::fabs(bl.total()));
        BOOST_CHECK_SMALL(bucketed.residual(), 0.02 * std::fabs(bl.total()));
    }

    // a next market whose quotes moved exactly as Bartlett expects: under
    // Bartlett nothing is left for the vol lines; under sticky delta the
    // whole expected move is
    const auto dynamics = ext::make_shared<FxModelImpliedDynamics>();
    FxPairMarket expected = rolled;
    {
        FxEvaluationDateScope scope(next);
        expected = FxSpotChange(dynamics).applied(rolled, 0.004);
    }
    const FxBlackVanillaPricer pricer(Option::Call, 1.0850, expiry, 1.0e6);
    const FxPnlExplain bl = fxPnlExplain(bartlett, pricer, expected);
    const FxPnlExplain sd = fxPnlExplain(stickyDelta, pricer, expected);
    printPnlExplain("expected move, Bartlett", bl);
    printPnlExplain("expected move, sticky delta", sd);
    BOOST_CHECK_CLOSE(bl.sizes[spot], 0.004, 1.0e-8);
    for (Size i : {atm, rr, bf}) {
        BOOST_CHECK_SMALL(bl.sizes[i], 1.0e-10);
        BOOST_CHECK_SMALL(bl.firstOrder[i], 1.0e-6);
    }
    BOOST_CHECK_GT(std::fabs(sd.sizes[atm]), 1.0e-4);
    BOOST_CHECK_SMALL(bl.unspannedResidual(), 1.0e-4);
    BOOST_CHECK_CLOSE(bl.total(), sd.total(), 1.0e-10);
    BOOST_CHECK_EQUAL(Settings::instance().evaluationDate(), data.today);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
