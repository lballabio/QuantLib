/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2026 Raghav Subbarao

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

#include <ql/experimental/fxslv/fxgreekcalculator.hpp>
#include <ql/pricingengines/blackcalculator.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/settings.hpp>
#include <typeinfo>

namespace QuantLib {

    namespace {

        enum ShiftIndex { ParallelAtm = 0, RiskReversals = 1, Butterflies = 2 };

        // Black on a market's smile at a strike, as AnalyticEuropeanEngine
        // prices a European vanilla on the market's process
        struct BlackOnSmile {
            Real spot, forward;
            DiscountFactor discount;
            Real totalVol;
        };

        BlackOnSmile blackOnSmile(const FxPairMarket& market, const Date& expiry, Real strike) {
            const auto black = market.blackProcess();
            const DiscountFactor Bd = black->riskFreeRate()->discount(expiry);
            const Real S = market.spot();
            return {S, S * black->dividendYield()->discount(expiry) / Bd, Bd,
                    FxVolQuoteSensitivities::totalVol(market, expiry, strike)};
        }

        Real
        blackValue(const FxPairMarket& market, Option::Type type, const Date& expiry, Real strike) {
            const BlackOnSmile b = blackOnSmile(market, expiry, strike);
            return blackFormula(type, strike, b.forward, b.totalVol, b.discount);
        }

        struct EvaluationDateRestorer {
            Date date = Settings::instance().evaluationDate();
            ~EvaluationDateRestorer() { Settings::instance().evaluationDate() = date; }
        };

        Date nextBusinessDay(const FxPairMarket& market) {
            return market.conventions().settlement().calendar().advance(market.asOf(), 1, Days);
        }

    }

    FxSmileGreeks FxVanillaGreekCalculator::smileGreeks(const FxVanillaRepricer&,
                                                        const FxGreekBumps&) const {
        QL_FAIL(name() << " does not give the greeks at fixed spot");
    }

    FxSpotGreeks FxVanillaGreekCalculator::spotGreeks(const FxVanillaRepricer&,
                                                      const FxGreekModel& model,
                                                      const FxGreekBumps&) const {
        QL_FAIL(name() << " does not give the " << model.name() << " spot greeks");
    }

    FxBlackGreekCalculator::FxBlackGreekCalculator(const FxPairMarket& market,
                                                   Real volBump,
                                                   Real riskReversalBump,
                                                   Real butterflyBump)
    : sensitivities_(
          market,
          {fxParallelAtmShift(market), fxRiskReversalShift(market), fxButterflyShift(market)},
          {volBump, riskReversalBump, butterflyBump}) {}

    bool FxBlackGreekCalculator::handlesPosition(const FxVanillaRepricer& pricer) const {
        // the same market, not an equal one: the surfaces are shared
        return !pricer.earlyExercise() &&
               ext::dynamic_pointer_cast<PlainVanillaPayoff>(pricer.option()->payoff()) &&
               pricer.market().volSurface() == sensitivities_.market().volSurface();
    }

    bool FxBlackGreekCalculator::handlesSmileGreeks(const FxVanillaRepricer& pricer,
                                                    const FxGreekBumps& bumps) const {
        return handlesPosition(pricer) && bumps.vol == sensitivities_.step(ParallelAtm) &&
               bumps.riskReversal == sensitivities_.step(RiskReversals) &&
               bumps.butterfly == sensitivities_.step(Butterflies);
    }

    bool FxBlackGreekCalculator::handlesSpotGreeks(const FxVanillaRepricer& pricer,
                                                   const FxGreekModel& model,
                                                   const FxGreekBumps& bumps) const {
        // these models exactly, not ones derived from them, which may differ
        const bool known = typeid(model) == typeid(FxStickyStrikeGreekModel) ||
                           typeid(model) == typeid(FxStickyDeltaGreekModel);
        return known && handlesPosition(pricer) && bumps.vol == sensitivities_.step(ParallelAtm);
    }

    const FxPairMarket& FxBlackGreekCalculator::rolled(const Date& next) const {
        if (rolled_.empty())
            rolled_.push_back(sensitivities_.market().rolled(next));
        return rolled_.front();
    }

    FxSmileGreeks FxBlackGreekCalculator::smileGreeks(const FxVanillaRepricer& pricer,
                                                      const FxGreekBumps& bumps) const {
        QL_REQUIRE(handlesSmileGreeks(pricer, bumps),
                   name() << " does not handle the greeks at fixed spot of this position");
        const auto& s = sensitivities_;
        const Option::Type type =
            ext::dynamic_pointer_cast<StrikedTypePayoff>(pricer.option()->payoff())->optionType();
        const Date expiry = pricer.expiry();
        const Real K = pricer.strike(), N = pricer.notional();
        auto V = [&](const FxPairMarket& m) { return N * blackValue(m, type, expiry, K); };

        FxSmileGreeks g;
        g.value = V(s.market());
        const Real dv = s.step(ParallelAtm);
        const Real up = V(s.shifted(ParallelAtm, true)), down = V(s.shifted(ParallelAtm, false));
        g.vega = (up - down) / (2.0 * dv);
        g.volga = (up - 2.0 * g.value + down) / (dv * dv);
        g.rega = (V(s.shifted(RiskReversals, true)) - V(s.shifted(RiskReversals, false))) / 2.0;
        g.sega = (V(s.shifted(Butterflies, true)) - V(s.shifted(Butterflies, false))) / 2.0;

        // the roll, built and priced on its own date
        const Date next = nextBusinessDay(s.market());
        EvaluationDateRestorer restorer;
        Settings::instance().evaluationDate() = next;
        g.theta = V(rolled(next)) - g.value;
        return g;
    }

    FxSpotGreeks FxBlackGreekCalculator::spotGreeks(const FxVanillaRepricer& pricer,
                                                    const FxGreekModel& model,
                                                    const FxGreekBumps& bumps) const {
        QL_REQUIRE(handlesSpotGreeks(pricer, model, bumps),
                   name() << " does not handle the " << model.name()
                          << " spot greeks of this position");
        const auto& s = sensitivities_;
        const Option::Type type =
            ext::dynamic_pointer_cast<StrikedTypePayoff>(pricer.option()->payoff())->optionType();
        const Date expiry = pricer.expiry();
        const Real K = pricer.strike(), N = pricer.notional();
        const bool stickyStrike = typeid(model) == typeid(FxStickyStrikeGreekModel);

        // delta and gamma in a market (today's, or one with its ATMs shifted)
        auto deltaGamma = [&](const FxPairMarket& m) -> std::pair<Real, Real> {
            if (stickyStrike) {
                // Black at the vol at the strike, held
                const BlackOnSmile b = blackOnSmile(m, expiry, K);
                const BlackCalculator black(type, K, b.forward, b.totalVol, b.discount);
                return {N * black.delta(b.spot), N * black.gamma(b.spot)};
            }
            // sticky delta: the smile at S (1 + h) is today's at K / (1 + h)
            const Real S = m.spot(), h = bumps.spot;
            const Real up = (1.0 + h) * blackValue(m, type, expiry, K / (1.0 + h));
            const Real mid = blackValue(m, type, expiry, K);
            const Real down = (1.0 - h) * blackValue(m, type, expiry, K / (1.0 - h));
            const Real ds = S * h;
            return {N * (up - down) / (2.0 * ds), N * (up - 2.0 * mid + down) / (ds * ds)};
        };
        const auto base = deltaGamma(s.market());
        const Real vanna = (deltaGamma(s.shifted(ParallelAtm, true)).first -
                            deltaGamma(s.shifted(ParallelAtm, false)).first) /
                           (2.0 * s.step(ParallelAtm));
        return {base.first, base.second, vanna};
    }

}
