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

#include <ql/experimental/fxslv/fxvanillagreeks.hpp>
#include <ql/exercise.hpp>
#include <ql/settings.hpp>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <utility>

namespace QuantLib {

    FxVanillaBumpRisk::FxVanillaBumpRisk(ext::shared_ptr<VanillaOption> option,
                                         FxPairMarket market,
                                         Real notional,
                                         Real spotBump,
                                         Real volBump,
                                         Real rrBump,
                                         Real bfBump,
                                         Size tGrid,
                                         Size xGrid,
                                         Size lvTimePts,
                                         Size lvStrikePts,
                                         Real lvStrikeSpread)
    : option_(std::move(option)), market_(std::move(market)), notional_(notional),
      spotBump_(spotBump), volBump_(volBump), rrBump_(rrBump), bfBump_(bfBump), tGrid_(tGrid),
      xGrid_(xGrid), lvTimePts_(lvTimePts), lvStrikePts_(lvStrikePts),
      lvStrikeSpread_(lvStrikeSpread) {
        QL_REQUIRE(option_ != nullptr, "null option");
        QL_REQUIRE(spotBump_ > 0.0 && volBump_ > 0.0, "spot and vol bumps must be positive");
        QL_REQUIRE(lvTimePts_ >= 2, "lvTimePts must be at least 2");
        QL_REQUIRE(lvStrikePts_ >= 2, "lvStrikePts must be at least 2");
        QL_REQUIRE(lvStrikeSpread_ > 0.0, "lvStrikeSpread must be positive");
        setLocalVolFallback(Null<Volatility>());
    }

    void FxVanillaBumpRisk::setLocalVolFallback(Volatility fallbackVol) {
        localVolFallback_ = fallbackVol;
        localVol_ = ext::dynamic_pointer_cast<FxLocalVolSurface>(
            market_.localVolProcess(fallbackVol)->localVolatility().currentLink());
        QL_ENSURE(localVol_, "the market's local vol is not an FxLocalVolSurface");
    }

    namespace {

        Size spotIndex(const std::vector<std::string>& names) {
            Size found = Null<Size>();
            for (Size i = 0; i < names.size(); ++i) {
                if (names[i].compare(0, 4, "spot") == 0) {
                    QL_REQUIRE(found == Null<Size>(),
                               "two spot changes: " << names[found] << ", " << names[i]);
                    found = i;
                }
            }
            return found;
        }

        Size indexOf(const std::vector<std::string>& names, const std::string& name) {
            for (Size i = 0; i < names.size(); ++i)
                if (names[i] == name)
                    return i;
            return Null<Size>();
        }

    }

    std::vector<std::pair<Size, Size>> fxVanillaCrossTerms(const std::vector<std::string>& names) {
        const Size spot = spotIndex(names), atm = indexOf(names, "parallel ATM");
        if (spot == Null<Size>() || atm == Null<Size>())
            return {};
        return {{spot, atm}, {atm, spot}};
    }

    FxVanillaGreeks fxVanillaGreeks(const FxSensitivities& s,
                                    const FxPairMarket& market,
                                    const Date& expiry,
                                    Real rrScale,
                                    Real bfScale) {
        const Real none = Null<Real>();
        const Size spot = spotIndex(s.names), atm = indexOf(s.names, "parallel ATM"),
                   rr = indexOf(s.names, "risk reversals"), bf = indexOf(s.names, "butterflies"),
                   roll = indexOf(s.names, "roll");
        auto first = [&](Size i) { return i == Null<Size>() ? none : s.first[i]; };
        auto second = [&](Size i, Size j) {
            return i == Null<Size>() || j == Null<Size>() ? none : s.second[i][j];
        };
        // a product, or a sum, of greeks some of which may be missing
        auto known = [&](std::initializer_list<Real> xs) {
            for (Real x : xs)
                if (x == none)
                    return false;
            return true;
        };
        auto scaled = [&](Real x, Real factor) { return x == none ? none : x * factor; };

        const Real S = market.spot();
        const Real Bf = market.blackProcess()->dividendYield()->discount(expiry);

        FxVanillaGreeks r;
        r.npv = s.value;
        r.spotDelta = scaled(first(spot), 1.0 / S);
        r.fwdDelta = scaled(r.spotDelta, 1.0 / Bf);
        r.spotGamma = scaled(second(spot, spot), 0.01 / S);
        r.fwdGamma = scaled(r.spotGamma, 1.0 / Bf);
        r.theta = first(roll);
        r.vega = scaled(first(atm), 0.01);
        r.rega = scaled(first(rr), rrScale);
        r.sega = scaled(first(bf), bfScale);
        r.vanna = scaled(second(spot, atm), 0.01 / S);
        r.navva = scaled(second(atm, spot), 1.0e-4);
        r.volga = scaled(second(atm, atm), 1.0e-4);

        // the hedge of the value in foreign currency, V/S: delta - V/S, and
        // its derivatives in spot and vol
        FxPremiumAdjustedGreeks& pa = r.premiumAdjusted;
        pa.spotDelta = known({r.spotDelta}) ? r.spotDelta - r.npv / S : none;
        pa.fwdDelta = scaled(pa.spotDelta, 1.0 / Bf);
        pa.spotGamma = known({r.spotGamma, r.spotDelta}) ?
                           r.spotGamma - 0.01 * r.spotDelta + 0.01 * r.npv / S :
                           none;
        pa.fwdGamma = scaled(pa.spotGamma, 1.0 / Bf);
        pa.vanna = known({r.vanna, r.vega}) ? r.vanna - r.vega / S : none;
        return r;
    }

    Real FxVanillaBumpRisk::rollTheta(const FxVanillaRepricer& pricer) const {
        const Date next = market_.conventions().settlement().calendar().advance(
            market_.asOf(), 1, Days);
        // the rolled market is built, and priced, on its own date
        struct EvaluationDateRestorer {
            Date date = Settings::instance().evaluationDate();
            ~EvaluationDateRestorer() { Settings::instance().evaluationDate() = date; }
        } restorer;
        Settings::instance().evaluationDate() = next;
        const FxPairMarket rolled = market_.rolled(next);
        // a market of its own, on a grid of its own
        const bool localVol = pricer.earlyExercise();
        const auto mesher = localVol ? pricer.makeMesher(rolled.blackProcess()) : nullptr;
        const auto process =
            localVol ? rolled.localVolProcess(localVolFallback_) : rolled.blackProcess();
        // an exercise window open today opens on the rolled date instead:
        // the rolled market's clock does not reach back to today
        const auto exercise = ext::dynamic_pointer_cast<AmericanExercise>(option_->exercise());
        if (exercise && exercise->dates().front() < next) {
            VanillaOption rolledOption(
                ext::dynamic_pointer_cast<StrikedTypePayoff>(option_->payoff()),
                ext::make_shared<AmericanExercise>(next, exercise->lastDate(),
                                                   exercise->payoffAtExpiry()));
            return pricer.valuation(rolledOption, process, mesher).value - pricer.value();
        }
        return pricer.valuation(process, mesher).value - pricer.value();
    }

    FxPairMarket FxVanillaBumpRisk::withSmileShifted(bool riskReversals, Real sign) const {
        // each pillar by the bump times sqrt(T_1M / T_pillar): the 1M pillar
        // moves by the bump and longer tenors by less
        const FxVolQuoteShift shift =
            riskReversals ? fxRiskReversalShift(market_) : fxButterflyShift(market_);
        return market_.withQuotes(
            shift.applied(market_.quotes(), sign * (riskReversals ? rrBump_ : bfBump_)));
    }

    FxGreekBumps FxVanillaBumpRisk::bumps() const {
        return {spotBump_, volBump_, rrBump_, bfBump_};
    }

    void FxVanillaBumpRisk::setGreekCalculators(
        std::vector<ext::shared_ptr<FxVanillaGreekCalculator>> calculators) {
        for (const auto& c : calculators)
            QL_REQUIRE(c != nullptr, "null greek calculator");
        calculators_ = std::move(calculators);
    }

    FxSmileGreeks FxVanillaBumpRisk::smileGreeks(const FxVanillaRepricer& pricer) const {
        // spot fixed: the surface as it stands, whatever the model, rebuilt
        // from each bumped set of quotes
        auto V = [&](const FxPairMarket& m) { return pricer.value(m); };
        const Real dv = volBump_;
        FxSmileGreeks g;
        g.value = pricer.value();
        const Real up = V(FxVanillaRepricer::withAtmsShifted(market_, +dv)),
                   down = V(FxVanillaRepricer::withAtmsShifted(market_, -dv));
        g.vega = (up - down) / (2.0 * dv);
        g.volga = (up - 2.0 * g.value + down) / (dv * dv);
        g.theta = rollTheta(pricer);
        g.rega = (V(withSmileShifted(true, +1.0)) - V(withSmileShifted(true, -1.0))) / 2.0;
        g.sega = (V(withSmileShifted(false, +1.0)) - V(withSmileShifted(false, -1.0))) / 2.0;
        return g;
    }

    FxVanillaGreeks FxVanillaBumpRisk::scaled(const FxSmileGreeks& smile,
                                              const FxSpotGreeks& spot) const {
        // V is in domestic currency for the notional, so dV/dS is an amount
        // of foreign currency: the spot hedge.
        // spotDelta = dV/dS                          (foreign ccy)
        // fwdDelta  = d(V/Bd)/dF = spotDelta / Bf    (foreign ccy, in forwards)
        // spotGamma = d²V/dS² * 0.01*S               (spotDelta change per 1% spot)
        // fwdGamma  = spotGamma / Bf                 (fwdDelta change per 1% fwd)
        // vega      = dV/dσ * 0.01                   (domestic per 1% vol)
        // vanna     = d²V/(dS dσ) * 0.01             (spotDelta change per 1% vol)
        // navva     = d²V/(dS dσ) * 0.01 * 0.01*S    (vega change per 1% spot)
        // volga     = d²V/dσ² * 0.01²                (vega change per 1% vol)
        const Real S = market_.spot();
        const Real pct1S = 0.01 * S;
        const Real Bf = market_.blackProcess()->dividendYield()->discount(
            option_->exercise()->lastDate());

        FxVanillaGreeks r;
        r.npv = smile.value;
        r.spotDelta = spot.delta;
        r.fwdDelta = r.spotDelta / Bf;
        r.spotGamma = spot.gamma * pct1S;
        r.fwdGamma = r.spotGamma / Bf;
        r.theta = smile.theta;
        r.vega = smile.vega * 0.01;
        r.vanna = spot.vanna * 0.01;
        r.navva = r.vanna * pct1S; // the same mixed partial
        r.volga = smile.volga * 0.01 * 0.01;
        r.rega = smile.rega;
        r.sega = smile.sega;

        // the hedge of the value in foreign currency, V/S: delta - V/S, and
        // its derivatives in spot and vol
        FxPremiumAdjustedGreeks& pa = r.premiumAdjusted;
        pa.spotDelta = r.spotDelta - r.npv / S;
        pa.fwdDelta = pa.spotDelta / Bf;
        pa.spotGamma = r.spotGamma - 0.01 * r.spotDelta + 0.01 * r.npv / S;
        pa.fwdGamma = pa.spotGamma / Bf;
        pa.vanna = r.vanna - r.vega / S;
        return r;
    }

    FxVanillaGreeks FxVanillaBumpRisk::calculate(FxGreekModel::Type model) const {
        if (model == FxGreekModel::FrozenLocalVol)
            return calculate(
                FxFrozenLocalVolGreekModel(lvTimePts_, lvStrikePts_, lvStrikeSpread_));
        return calculate(*makeFxGreekModel(model));
    }

    FxVanillaGreeks FxVanillaBumpRisk::calculate(const FxGreekModel& model) const {
        QL_REQUIRE(Settings::instance().evaluationDate() == market_.asOf(),
                   "the evaluation date (" << Settings::instance().evaluationDate()
                                           << ") must be the market's date (" << market_.asOf()
                                           << ")");
        // A European option is priced by the smile, which local vol rebuilt
        // from the same surface reprices; with early exercise, by local vol,
        // on one grid, today's, for every bump of the market
        const FxVanillaRepricer pricer(option_, market_, notional_, tGrid_, xGrid_,
                                       localVolFallback_);
        QL_REQUIRE(!pricer.earlyExercise() || model.handlesEarlyExercise(),
                   model.name() << " greeks need a European option");
        const FxGreekBumps b = bumps();
        auto smile = [&]() {
            for (const auto& c : calculators_)
                if (c->handlesSmileGreeks(pricer, b))
                    return c->smileGreeks(pricer, b);
            return smileGreeks(pricer);
        };
        auto spot = [&]() {
            for (const auto& c : calculators_)
                if (c->handlesSpotGreeks(pricer, model, b))
                    return c->spotGreeks(pricer, model, b);
            return model.spotGreeks(pricer, spotBump_, volBump_);
        };
        return scaled(smile(), spot());
    }

    ext::shared_ptr<FixedLocalVolSurface>
    FxVanillaBumpRisk::buildFixedLocalVolSurface(const std::vector<Time>& times,
                                                  const std::vector<Real>& strikes) const 
    {
        QL_REQUIRE(!times.empty(), "time grid is empty");
        QL_REQUIRE(!strikes.empty(), "strike grid is empty");

        auto lvMatrix = ext::make_shared<Matrix>(strikes.size(), times.size());
        for (Size ti = 0; ti < times.size(); ++ti)
            for (Size si = 0; si < strikes.size(); ++si)
                (*lvMatrix)[si][ti] = localVol_->localVol(times[ti], strikes[si], true);

        return ext::make_shared<FixedLocalVolSurface>(
            market_.asOf(), times, strikes, lvMatrix,
            market_.tradingTimeDayCounter());
    }

    void FxVanillaBumpRisk::printLocalVolComparison(const std::vector<Time>& times,
                                                     const std::vector<Real>& strikes,
                                                     std::ostream& out) const {
        const Size nT = times.size();
        const Size nK = strikes.size();

        // Dupire local vols, or the cells where they fail or fall back
        std::vector<std::vector<Real>> dupire(nK, std::vector<Real>(nT, Null<Real>()));
        std::vector<std::vector<bool>> fellBack(nK, std::vector<bool>(nT, false));
        std::vector<std::string> errors;
        Size nFallbacks = 0;
        for (Size si = 0; si < nK; ++si) {
            for (Size ti = 0; ti < nT; ++ti) {
                try {
                    const Size before = localVol_->fallbacks();
                    dupire[si][ti] = localVol_->localVol(times[ti], strikes[si], true);
                    if (localVol_->fallbacks() > before) {
                        fellBack[si][ti] = true;
                        ++nFallbacks;
                    }
                } catch (Error& e) {
                    if (errors.empty())
                        errors.emplace_back(e.what());
                    else
                        errors.emplace_back();
                }
            }
        }
        ext::shared_ptr<FixedLocalVolSurface> fixedLV;
        if (errors.empty()) {
            fixedLV = buildFixedLocalVolSurface(times, strikes);
            fixedLV->enableExtrapolation();
        }

        const int wt = 10;
        const int wv = 9;
        const int wk = 8;

        out << "\n--- Local vol surface: Dupire (D) vs FixedLocalVolSurface (F) ---\n";
        out << "(err on a D row = Dupire failed there; * = the fallback vol was used)\n";
        out << std::setw(wk) << "K\\t";
        for (Time t : times)
            out << std::setw(wt) << std::fixed << std::setprecision(2) << t;
        out << "\n" << std::string(wk + wt * nT, '-') << "\n";

        for (Size si = 0; si < nK; ++si) {
            const Real K = strikes[si];
            out << std::setw(wk - 1) << std::fixed << std::setprecision(4) << K << "D";
            for (Size ti = 0; ti < nT; ++ti) {
                std::ostringstream cell;
                if (dupire[si][ti] == Null<Real>())
                    cell << "err";
                else
                    cell << std::fixed << std::setprecision(2) << dupire[si][ti] * 100.0
                         << (fellBack[si][ti] ? "*" : "");
                out << std::setw(wv) << cell.str();
            }
            out << "\n";

            if (fixedLV) {
                out << std::setw(wk - 1) << std::fixed << std::setprecision(4) << K << "F";
                for (Size ti = 0; ti < nT; ++ti)
                    out << std::setw(wv) << std::fixed << std::setprecision(2)
                        << fixedLV->localVol(times[ti], K, true) * 100.0;
                out << "\n";
            }
            out << "\n";
        }

        if (errors.empty() && nFallbacks == 0) {
            out << "\nDupire local vol defined on the whole grid.\n";
        } else if (errors.empty()) {
            out << "\nDupire local vol not defined at " << nFallbacks << " / " << nT * nK
                << " cells, where the fallback vol was used.\n";
        } else {
            out << "\nDupire failed at " << errors.size() << " / " << nT * nK
                << " cells; the first error was:\n  " << errors.front() << "\n";
        }
    }

}
