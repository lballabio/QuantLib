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

#include <ql/experimental/fxslv/fxpnlexplain.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <algorithm>
#include <cmath>
#include <set>

namespace QuantLib {

    FxPnlExplainResult fxVanillaPnlExplain(Option::Type type,
                                           Real strike,
                                           const Date& expiry,
                                           Real notional,
                                           const FxPairMarket& today,
                                           const FxPairMarket& next,
                                           FxPnlExplainType explainType) {
        QL_REQUIRE(today.conventions().name() == next.conventions().name(),
                   "the markets are of different pairs: " << today.conventions().name()
                                                          << " and " << next.conventions().name());
        QL_REQUIRE(today.quotes().tenors == next.quotes().tenors &&
                       today.quotes().deltas == next.quotes().deltas,
                   "the markets must quote the same vol tenors and deltas");
        QL_REQUIRE(next.asOf() > today.asOf(), "the next market must follow today's");
        QL_REQUIRE(expiry > next.asOf(), "the option must expire after the next date");

        // the states, all quoted with smile strangles
        const FxPairMarket m0 = today.smileStrangles();
        const FxPairMarket mN = next.smileStrangles();
        const FxPairMarket mR = today.rolled(next.asOf());
        const Size nPillars = m0.pillars().size();

        // the ATM vols' expected move per dF/F, by pillar, from today's smiles
        std::vector<Real> atmSensitivities(nPillars, 0.0);
        if (explainType == FxPnlExplainType::Bartlett)
            for (Size i = 0; i < nPillars; ++i)
                atmSensitivities[i] =
                    m0.volSurface()->pillarSmileSection(i)->atmVolForwardSensitivity();
        // a market with spot (and curves) moved, and the ATMs by their
        // expected change given each pillar's forward move
        auto movedSpot = [&](const FxPairMarket& before, Real spot,
                             const Handle<YieldTermStructure>& fCurve,
                             const Handle<YieldTermStructure>& dCurve) {
            const FxPairMarket moved = before.withSpot(spot).withCurves(fCurve, dCurve);
            FxVolQuotes quotes = moved.quotes();
            bool changed = false;
            for (Size i = 0; i < nPillars; ++i) {
                if (atmSensitivities[i] == 0.0)
                    continue;
                const Date& pillar = moved.pillars()[i];
                const Real r = moved.forward(pillar) / before.forward(pillar) - 1.0;
                quotes.atms[i] += atmSensitivities[i] * r;
                changed = true;
            }
            return changed ? moved.withQuotes(quotes) : moved;
        };

        // rolled quotes, next spot and curves (and expected ATM moves)
        const FxPairMarket mS =
            movedSpot(mR, mN.spot(), mN.foreignCurve(), mN.domesticCurve());
        FxVolQuotes quotesA = mS.quotes();  // next ATMs and events
        quotesA.atms = mN.quotes().atms;
        const FxPairMarket mA = mS.withQuotes(quotesA).withEvents(mN.events());
        FxVolQuotes quotesRR = quotesA;  // next risk reversals
        quotesRR.riskReversals = mN.quotes().riskReversals;
        const FxPairMarket mRR = mA.withQuotes(quotesRR);

        auto vol = [&](const FxPairMarket& m) { return m.marketVol(expiry, strike); };
        const Volatility vol0 = vol(m0), volR = vol(mR), volS = vol(mS), volA = vol(mA),
                         volRR = vol(mRR), volN = vol(mN);

        // Black value of the option in a market, at a vol
        const Actual365Fixed dc;
        auto value = [&](const FxPairMarket& m, Volatility v) {
            const auto [dfor, ddom] = m.settlementDiscounts(expiry);
            const Real fwd = m.spot() * dfor / ddom;
            const Real stdDev = v * std::sqrt(dc.yearFraction(m.asOf(), expiry));
            return notional * blackFormula(type, strike, fwd, stdDev, ddom);
        };

        // Black greeks in the forward and vol, at today's market
        const auto [dfor0, ddom0] = m0.settlementDiscounts(expiry);
        const Real f0 = m0.spot() * dfor0 / ddom0;
        const Time t0 = dc.yearFraction(m0.asOf(), expiry);
        const Real sd = vol0 * std::sqrt(t0);
        const Real d1 = std::log(f0 / strike) / sd + sd / 2.0, d2 = d1 - sd;
        const NormalDistribution phi;
        const CumulativeNormalDistribution cdf;
        const Real scale = notional * ddom0;
        const Real delta = scale * (type == Option::Call ? cdf(d1) : cdf(d1) - 1.0);
        const Real gamma = scale * phi(d1) / (f0 * sd);
        const Real vega = scale * f0 * phi(d1) * std::sqrt(t0);
        const Real vanna = -scale * phi(d1) * d2 / vol0;
        const Real volga = vega * d1 * d2 / vol0;

        // smile-adjusted delta and gamma: the option's vol along the moves
        // of today's forward, by central differences in the forward
        Real deltaAdjusted = delta, gammaAdjusted = gamma;
        if (explainType != FxPnlExplainType::Black) {
            const Real h = 1.0e-3;
            auto volAtSpot = [&](Real spot) {
                return vol(movedSpot(m0, spot, m0.foreignCurve(), m0.domesticCurve()));
            };
            const Volatility up = volAtSpot(m0.spot() * (1.0 + h));
            const Volatility down = volAtSpot(m0.spot() * (1.0 - h));
            const Real volF = (up - down) / (2.0 * h * f0);
            const Real volFF = (up - 2.0 * vol0 + down) / (h * f0 * h * f0);
            deltaAdjusted = delta + vega * volF;
            gammaAdjusted = gamma + 2.0 * vanna * volF + volga * volF * volF + vega * volFF;
        }

        // split of the roll on the option's fixed-expiry smile, re-anchored
        // to the next date at the rolled spot
        const FxExpiryQuotes q0 = m0.expiryQuotes(expiry), qR = mR.expiryQuotes(expiry);
        auto rollVol = [&](Volatility atm, const std::vector<Volatility>& rrs,
                           const std::vector<Volatility>& bfs) {
            return mR.smileSection(expiry, FxExpiryQuotes{atm, rrs, bfs})->volByStrike(strike);
        };
        const Volatility rollStart = rollVol(q0.atm, q0.riskReversals, q0.butterflies);
        const Volatility rollAtm = rollVol(qR.atm, q0.riskReversals, q0.butterflies);
        const Volatility rollRr = rollVol(qR.atm, qR.riskReversals, q0.butterflies);
        const Volatility rollBf = rollVol(qR.atm, qR.riskReversals, qR.butterflies);

        const Real dF = mN.forward(expiry) - mR.forward(expiry);
        const Real v0 = value(m0, vol0), vN = value(mN, volN);

        FxPnlExplainResult r{};
        r.type = explainType;
        r.forwardToday = f0;
        r.forwardRolled = mR.forward(expiry);
        r.forwardNext = mN.forward(expiry);
        r.volToday = vol0;
        r.volRolled = volR;
        r.volNext = volN;

        r.total = vN - v0;
        r.theta = value(mR, vol0) - v0;
        r.volRollAtm = vega * (rollAtm - rollStart);
        r.volRollRiskReversal = vega * (rollRr - rollAtm);
        r.volRollButterfly = vega * (rollBf - rollRr);
        r.volRollOther = vega * (volR - vol0) - r.volRollAtm - r.volRollRiskReversal -
                         r.volRollButterfly;
        r.delta = deltaAdjusted * dF;
        r.gamma = 0.5 * gammaAdjusted * dF * dF;
        if (explainType == FxPnlExplainType::Black) {
            r.spotSmileVega = vega * (volS - volR);
            r.spotSmileVanna = vanna * dF * (volS - volR);
        }
        r.vegaAtm = vega * (volA - volS);
        r.vegaRiskReversal = vega * (volRR - volA);
        r.vegaButterfly = vega * (volN - volRR);
        r.vannaAtm = vanna * dF * (volA - volS);
        r.vannaRiskReversal = vanna * dF * (volRR - volA);
        r.vannaButterfly = vanna * dF * (volN - volRR);
        // the smile-adjusted gamma contains the volga of the spot step
        const Volatility volgaStart = explainType == FxPnlExplainType::Black ? volR : volS;
        r.volga = 0.5 * volga * (volN - volgaStart) * (volN - volgaStart);
        r.residual = r.total - (r.theta + r.volRollAtm + r.volRollRiskReversal +
                                r.volRollButterfly + r.volRollOther + r.delta + r.gamma +
                                r.spotSmileVega + r.spotSmileVanna + r.vegaAtm +
                                r.vegaRiskReversal + r.vegaButterfly + r.vannaAtm +
                                r.vannaRiskReversal + r.vannaButterfly + r.volga);
        return r;
    }


    // the P&L explain along market changes

    Real FxPnlExplain::explained() const {
        Real sum = 0.0;
        for (Size i = 0; i < firstOrder.size(); ++i) {
            sum += firstOrder[i] + secondOrder[i];
            for (Size j = i + 1; j < firstOrder.size(); ++j)
                sum += cross[i][j];
        }
        return sum;
    }

    std::vector<std::pair<Size, Size>> fxSpotCrossTerms(const FxRiskEngine& engine) {
        const auto& changes = engine.changes();
        Size spot = Null<Size>();
        for (Size i = 0; i < changes.size(); ++i) {
            if (changes[i]->name().compare(0, 4, "spot") == 0) {
                QL_REQUIRE(spot == Null<Size>(), "two spot changes: "
                                                     << changes[spot]->name() << ", "
                                                     << changes[i]->name());
                spot = i;
            }
        }
        std::vector<std::pair<Size, Size>> result;
        if (spot == Null<Size>())
            return result;
        for (Size i = 0; i < changes.size(); ++i)
            if (i != spot && changes[i]->isDifferentiable())
                result.emplace_back(std::min(spot, i), std::max(spot, i));
        return result;
    }

    FxPnlExplain fxPnlExplain(const FxRiskEngine& engine,
                              const FxPositionPricer& pricer,
                              const FxPairMarket& next) {
        return fxPnlExplain(engine, pricer, next, fxSpotCrossTerms(engine));
    }

    FxPnlExplain fxPnlExplain(const FxRiskEngine& engine,
                              const FxPositionPricer& pricer,
                              const FxPairMarket& next,
                              const std::vector<std::pair<Size, Size>>& crossTerms) {
        const auto& changes = engine.changes();
        const Size n = changes.size();
        const FxPairMarket& today = engine.market();
        QL_REQUIRE(next.asOf() >= today.asOf(), "the next market (" << next.asOf()
                                                    << ") is before today's (" << today.asOf()
                                                    << ")");

        // ------------------------------------------------------------------
        // TO REVIEW (vanna vs navva): with change i applied before change j
        // on the walk, the cross term of the expansion is second[j][i], the
        // derivative along the LATER change taken on markets moved by the
        // EARLIER one.  For spot then the ATM vol that is navva, the change
        // of vega with spot, and not vanna, the change of delta with vol,
        // which the vanilla report shows (fxVanillaGreeks()).  The two are
        // equal when the changes commute (sticky delta: quotes held as spot
        // moves); with dynamics that move the quotes (sticky strike,
        // Bartlett) they differ by vega times the change of the dynamics'
        // vol move with the vol level, and near the forward even in sign.
        // Navva hardly depends on the dynamics: the dynamics enter through
        // the delta and gamma of the spot change instead, so the vol lines
        // are the vol move the dynamics did not expect.  So the spot x vol
        // line of this explain will not reconcile with the report's vanna;
        // the report should show navva beside it.  The other order (vol
        // before spot) would use vanna, but would measure the vol change
        // before the dynamics moved the quotes.
        //
        // TO REVIEW (parallel vol changes): a dynamics that moves the quotes
        // (Bartlett, sticky strike) moves each pillar and delta by its own
        // amount, so the rest of the quotes' move after the spot change is
        // not parallel.  The parallel ATM, RR and BF changes of
        // fxStandardChanges() then leave part of it, 5-10% of the P&L on
        // the test market, to the unspanned residual; fxBucketedChanges()
        // spans it (residual 1e-6 of the P&L).  So an explain wants the
        // bucketed changes, summed by kind for display, while a risk
        // report can keep the parallel ones.
        // ------------------------------------------------------------------
        std::set<std::pair<Size, Size>> pairs;
        for (const auto& p : crossTerms) {
            QL_REQUIRE(p.first != p.second, "cross term (" << p.first << ", " << p.first
                                                           << ") is a diagonal one");
            const Size i = std::min(p.first, p.second), j = std::max(p.first, p.second);
            pairs.emplace(j, i); // along the later change, on markets moved by the earlier
        }
        const FxSensitivities sensitivities = engine.sensitivities(
            pricer, std::vector<std::pair<Size, Size>>(pairs.begin(), pairs.end()));

        FxPnlExplain result;
        result.names = sensitivities.names;
        result.startValue = sensitivities.value;
        result.sizes = Array(n, 0.0);
        result.firstOrder = Array(n, 0.0);
        result.secondOrder = Array(n, 0.0);
        result.cross = Matrix(n, n, 0.0);

        // the walk: each change measured from the market with the earlier
        // ones applied, and applied to it, on that market's date
        FxPairMarket m = today;
        Real value = result.startValue; // the value of m, while known
        for (Size k = 0; k < n; ++k) {
            const FxMarketChange& change = *changes[k];
            Real size;
            {
                FxEvaluationDateScope scope(m.asOf());
                size = change.measured(m, next);
            }
            result.sizes[k] = size;
            if (change.isDifferentiable()) {
                FxEvaluationDateScope scope(m.asOf());
                result.firstOrder[k] = sensitivities.first[k] * size;
                result.secondOrder[k] = 0.5 * sensitivities.second[k][k] * size * size;
                m = change.applied(m, size);
                value = Null<Real>();
            } else {
                // finite: its P&L on the walk, the changed market built
                // and priced on the date it moves to
                if (value == Null<Real>())
                    value = fxValueOn(pricer, m);
                const Date date = change.applied(m, size).asOf();
                FxEvaluationDateScope scope(date);
                m = change.applied(m, size);
                const Real after = pricer.value(m);
                result.firstOrder[k] = after - value;
                value = after;
            }
        }
        for (const auto& p : pairs) {
            const Size j = p.first, i = p.second;
            result.cross[i][j] = sensitivities.second[j][i] * result.sizes[i] * result.sizes[j];
        }
        result.pathEndValue = value != Null<Real>() ? value : fxValueOn(pricer, m);
        result.endValue = fxValueOn(pricer, next);
        return result;
    }

}
