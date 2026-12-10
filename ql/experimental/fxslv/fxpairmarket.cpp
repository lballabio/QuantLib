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

#include <ql/experimental/fxslv/conventions/fxtenorexpiry.hpp>
#include <ql/experimental/fxslv/fxlocalvolsurface.hpp>
#include <ql/experimental/fxslv/fxpairmarket.hpp>
#include <ql/experimental/fxslv/fxsettlementforeigncurve.hpp>
#include <ql/experimental/fxslv/tradingtime/tradingtimedaycounter.hpp>
#include <ql/experimental/fxslv/tradingtime/tradingtimeyieldtermstructure.hpp>
#include <ql/pricingengines/blackdeltacalculator.hpp>
#include <ql/quotes/simplequote.hpp>
#include <ql/settings.hpp>
#include <ql/termstructures/yield/impliedtermstructure.hpp>
#include <ql/time/daycounters/actual365fixed.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

namespace QuantLib {

    FxEvaluationDateScope::FxEvaluationDateScope(const Date& date)
    : saved_(Settings::instance().evaluationDate()), changed_(date != saved_) {
        if (changed_)
            Settings::instance().evaluationDate() = date;
    }

    FxEvaluationDateScope::~FxEvaluationDateScope() {
        if (changed_)
            Settings::instance().evaluationDate() = saved_;
    }

    FxPairMarket::FxPairMarket(const Date& asOf,
                               FxPairConventions conventions,
                               Real spot,
                               Handle<YieldTermStructure> foreignCurve,
                               Handle<YieldTermStructure> domesticCurve,
                               FxVolQuotes quotes,
                               std::vector<FxVolEvent> events,
                               FxVolSurfaceConfig config)
    : FxPairMarket(Data{asOf, std::move(conventions), makeQuoteHandle(spot),
                        std::move(foreignCurve), std::move(domesticCurve), std::move(quotes),
                        std::move(events), config, {}}) {}

    FxPairMarket::FxPairMarket(Data data) : built_(ext::make_shared<Built>()) {
        const std::string name = data.conventions.name();
        QL_REQUIRE(data.asOf != Date(), name << ": no as-of date given");
        QL_REQUIRE(data.valuationTime > 0.0 && data.valuationTime <= 1.0,
                   name << ": valuation time of day " << data.valuationTime << " not in (0, 1]");
        QL_REQUIRE(data.spot->value() > 0.0, name << ": non-positive spot " << data.spot->value());
        QL_REQUIRE(!data.foreignCurve.empty() && !data.domesticCurve.empty(),
                   name << ": both curves must be given");
        checkFxVolQuotes(data.quotes, name);
        data.pillars = fxExpiryDates(data.asOf, data.quotes.tenors, data.conventions.settlement());
        data_ = ext::make_shared<const Data>(std::move(data));
    }

    std::pair<DiscountFactor, DiscountFactor>
    FxPairMarket::settlementDiscounts(const Date& expiry) const {
        return fxSettlementDiscounts(conventions().settlement(), asOf(), expiry, **foreignCurve(),
                                     **domesticCurve());
    }

    Real FxPairMarket::forward(const Date& expiry) const {
        const auto [dfor, ddom] = settlementDiscounts(expiry);
        return spot() * dfor / ddom;
    }

    const ext::shared_ptr<FxVarianceSurface>& FxPairMarket::volSurface() const {
        if (!built_->surface)
            built_->surface =
                makeFxVolSurface(asOf(), conventions(), spotQuote(), quotes(), foreignCurve(),
                                 domesticCurve(), events(), config(), valuationTime());
        return built_->surface;
    }

    Volatility FxPairMarket::marketVol(const Date& expiry, Real strike) const {
        return volSurface()->marketVol(expiry, strike);
    }

    Volatility
    FxPairMarket::marketVol(const Date& expiry, Real strike, const FxExpiryCut& cut) const {
        return volSurface()->marketVol(expiry, strike, cut);
    }

    ext::shared_ptr<FxSmileSection>
    FxPairMarket::section(const FxPairConventions& conventions,
                          const Date& expiry,
                          Volatility atm,
                          const std::vector<Volatility>& riskReversals,
                          const std::vector<Volatility>& butterflies) const {
        auto handles = [](const std::vector<Volatility>& values) {
            std::vector<Handle<Quote>> result;
            for (Volatility v : values)
                result.push_back(makeQuoteHandle(v));
            return result;
        };
        const auto smileQuotes = ext::make_shared<FxRrBfQuotes>(
            makeQuoteHandle(atm), handles(riskReversals), handles(butterflies), quotes().deltas,
            conventions.flyType());
        return makeFxSmileSection(config().model, expiry, spotQuote(), smileQuotes, foreignCurve(),
                                  domesticCurve(), conventions.deltaType(asOf(), expiry), conventions.atmType(),
                                  conventions.settlement(), asOf());
    }

    ext::shared_ptr<FxSmileSection>
    FxPairMarket::smileSection(const Date& expiry, const FxExpiryQuotes& quotes) const {
        return section(conventions().withFlyType(FxRrBfQuotes::SmileStrangle), expiry, quotes.atm,
                       quotes.riskReversals, quotes.butterflies);
    }

    FxExpiryQuotes FxPairMarket::expiryQuotes(const Date& expiry) const {
        const auto& surface = volSurface();
        // total variance: the same on any time axis
        return detail::fxSmileQuotes(*this, expiry, spot(), [&](Real k) {
            return std::sqrt(surface->blackVariance(expiry, k, true));
        });
    }

    namespace detail {

        FxExpiryQuotes fxSmileQuotes(const FxPairMarket& market,
                                     const Date& expiry,
                                     Real spot,
                                     const std::function<Real(Real)>& totalVol) {
            const FxPairConventions& conventions = market.conventions();
            const Date& asOf = market.asOf();
            const auto [dfor, ddom] = market.settlementDiscounts(expiry);
            const Time t = Actual365Fixed().yearFraction(asOf, expiry);
            const Real fwd = spot * dfor / ddom;
            auto calculator = [&](Option::Type type, Real k) {
                return BlackDeltaCalculator(type, conventions.deltaType(asOf, expiry), spot, ddom,
                                            dfor, totalVol(k));
            };
            // strikes at which the conventions hold at the smile's own vol, by
            // fixed-point iteration on the strike
            auto solve = [&](auto strikeAtVol) {
                Real k = fwd;
                for (Size n = 0; n < 200; ++n) {
                    const Real next = strikeAtVol(k);
                    if (std::fabs(next - k) < 1.0e-12 * fwd)
                        return next;
                    k = next;
                }
                QL_FAIL("no strike found on the smile expiring " << expiry);
            };

            FxExpiryQuotes result;
            const Real kAtm = solve([&](Real k) {
                return calculator(Option::Call, k).atmStrike(conventions.atmType());
            });
            result.atm = totalVol(kAtm) / std::sqrt(t);
            for (Real d : market.quotes().deltas) {
                const Real kc =
                    solve([&](Real k) { return calculator(Option::Call, k).strikeFromDelta(d); });
                const Real kp =
                    solve([&](Real k) { return calculator(Option::Put, k).strikeFromDelta(-d); });
                const Volatility call = totalVol(kc) / std::sqrt(t),
                                 put = totalVol(kp) / std::sqrt(t);
                result.riskReversals.push_back(call - put);
                result.butterflies.push_back((call + put) / 2.0 - result.atm);
            }
            return result;
        }

    }

    std::vector<FxLocalSmileSensitivities>
    FxPairMarket::localSmileSensitivities(const Date& expiry,
                                          const std::vector<Real>& strikes,
                                          Volatility bump,
                                          FxSmileSensitivityMethod method) const {
        QL_REQUIRE(bump > 0.0, "the bump must be positive, got " << bump);
        QL_REQUIRE(!strikes.empty(), "no strikes given");
        const FxExpiryQuotes base = expiryQuotes(expiry);
        const Size n = base.riskReversals.size();
        if (method == FxSmileSensitivityMethod::ImplicitFunction)
            return implicitSmileSensitivities(expiry, base, strikes, bump);

        // the change in each strike's vol between the fits to the quotes
        // moved one way and the other, per unit of the quote
        auto sensitivities = [&](auto move) {
            FxExpiryQuotes up = base, down = base;
            move(up, bump);
            move(down, -bump);
            auto fit = [&](const FxExpiryQuotes& quotes) {
                try {
                    return smileSection(expiry, quotes);
                } catch (Error& e) {
                    QL_FAIL("cannot fit the smile expiring " << expiry << " with a quote bumped by "
                                                             << bump << " (try a smaller bump): "
                                                             << e.what());
                }
            };
            const auto smileUp = fit(up), smileDown = fit(down);
            std::vector<Real> result;
            for (Real k : strikes)
                result.push_back((smileUp->volByStrike(k) - smileDown->volByStrike(k)) /
                                 (2.0 * bump));
            return result;
        };

        std::vector<FxLocalSmileSensitivities> result;
        for (Real k : strikes) {
            QL_REQUIRE(k > 0.0, "strike must be positive, got " << k);
            result.push_back({k, marketVol(expiry, k), 0.0, std::vector<Real>(n),
                              std::vector<Real>(n)});
        }
        const std::vector<Real> atm =
            sensitivities([](FxExpiryQuotes& q, Real d) { q.atm += d; });
        for (Size i = 0; i < strikes.size(); ++i)
            result[i].atm = atm[i];
        for (Size j = 0; j < n; ++j) {
            const std::vector<Real> rr =
                sensitivities([j](FxExpiryQuotes& q, Real d) { q.riskReversals[j] += d; });
            const std::vector<Real> bf =
                sensitivities([j](FxExpiryQuotes& q, Real d) { q.butterflies[j] += d; });
            for (Size i = 0; i < strikes.size(); ++i) {
                result[i].riskReversals[j] = rr[i];
                result[i].butterflies[j] = bf[i];
            }
        }
        return result;
    }

    std::vector<FxLocalSmileSensitivities>
    FxPairMarket::implicitSmileSensitivities(const Date& expiry,
                                             const FxExpiryQuotes& base,
                                             const std::vector<Real>& strikes,
                                             Volatility bump) const {
        const Size n = base.riskReversals.size();
        const auto smile = smileSection(expiry, base);
        QL_REQUIRE(smile->hasFitSensitivities(),
                   "the smile model has no fit sensitivities (its fit is not a least-squares "
                   "fit to its quotes): use FxSmileSensitivityMethod::Refit");

        // the quotes with each one moved up and down: the ATM, then the
        // risk reversal and butterfly of each delta
        auto smileQuotes = [&](const FxExpiryQuotes& q) {
            auto handles = [](const std::vector<Volatility>& values) {
                std::vector<Handle<Quote>> result;
                for (Volatility v : values)
                    result.push_back(makeQuoteHandle(v));
                return result;
            };
            return ext::make_shared<FxRrBfQuotes>(makeQuoteHandle(q.atm),
                                                  handles(q.riskReversals),
                                                  handles(q.butterflies), quotes().deltas,
                                                  FxRrBfQuotes::SmileStrangle);
        };
        std::vector<ext::shared_ptr<FxSmileQuotes>> up, down;
        auto addMove = [&](auto move) {
            FxExpiryQuotes u = base, d = base;
            move(u, bump);
            move(d, -bump);
            up.push_back(smileQuotes(u));
            down.push_back(smileQuotes(d));
        };
        addMove([](FxExpiryQuotes& q, Real d) { q.atm += d; });
        for (Size j = 0; j < n; ++j) {
            addMove([j](FxExpiryQuotes& q, Real d) { q.riskReversals[j] += d; });
            addMove([j](FxExpiryQuotes& q, Real d) { q.butterflies[j] += d; });
        }

        const Matrix s = smile->fitSensitivities(strikes, up, down, bump);
        std::vector<FxLocalSmileSensitivities> result;
        for (Size i = 0; i < strikes.size(); ++i) {
            FxLocalSmileSensitivities r{strikes[i], marketVol(expiry, strikes[i]), s[i][0],
                                        std::vector<Real>(n), std::vector<Real>(n)};
            for (Size j = 0; j < n; ++j) {
                r.riskReversals[j] = s[i][1 + 2 * j];
                r.butterflies[j] = s[i][2 + 2 * j];
            }
            result.push_back(std::move(r));
        }
        return result;
    }

    FxLocalSmileSensitivities
    FxPairMarket::localSmileSensitivities(const Date& expiry,
                                          Real strike,
                                          Volatility bump,
                                          FxSmileSensitivityMethod method) const {
        return localSmileSensitivities(expiry, std::vector<Real>{strike}, bump, method).front();
    }

    void FxPairMarket::buildTradingTime() const {
        if (built_->tradingTimeBuilt)
            return;
        const auto& clock = volSurface()->tradingTimeStructure();
        built_->ttDomestic = Handle<YieldTermStructure>(
            ext::make_shared<TradingTimeYieldTermStructure>(domesticCurve(), clock));
        built_->ttForeign = Handle<YieldTermStructure>(
            ext::make_shared<TradingTimeYieldTermStructure>(foreignCurve(), clock));
        built_->tradingTimeBuilt = true;
    }

    const Handle<TradingTimeTermStructure>& FxPairMarket::tradingTime() const {
        return volSurface()->tradingTimeStructure();
    }

    DayCounter FxPairMarket::tradingTimeDayCounter() const {
        return TradingTimeDayCounter(tradingTime());
    }

    const Handle<YieldTermStructure>& FxPairMarket::tradingTimeDomesticCurve() const {
        buildTradingTime();
        return built_->ttDomestic;
    }

    const Handle<YieldTermStructure>& FxPairMarket::tradingTimeForeignCurve() const {
        buildTradingTime();
        return built_->ttForeign;
    }

    ext::shared_ptr<GeneralizedBlackScholesProcess> FxPairMarket::blackProcess() const {
        const Handle<YieldTermStructure> settlementForeign(
            ext::make_shared<FxSettlementForeignCurve>(
                tradingTimeForeignCurve(), tradingTimeDomesticCurve(), conventions().settlement()));
        return ext::make_shared<GeneralizedBlackScholesProcess>(
            spotQuote(), settlementForeign, tradingTimeDomesticCurve(),
            Handle<BlackVolTermStructure>(volSurface()));
    }

    ext::shared_ptr<GeneralizedBlackScholesProcess>
    FxPairMarket::localVolProcess(Volatility fallback) const {
        return makeFxLocalVolProcess(spotQuote(), tradingTimeForeignCurve(),
                                     tradingTimeDomesticCurve(), conventions().settlement(),
                                     Handle<BlackVolTermStructure>(volSurface()), fallback);
    }

    FxPairMarket FxPairMarket::withSpot(Real spot) const {
        Data d = *data_;
        d.spot = makeQuoteHandle(spot);
        return FxPairMarket(std::move(d));
    }

    FxPairMarket FxPairMarket::withCurves(Handle<YieldTermStructure> foreignCurve,
                                          Handle<YieldTermStructure> domesticCurve) const {
        Data d = *data_;
        d.foreignCurve = std::move(foreignCurve);
        d.domesticCurve = std::move(domesticCurve);
        return FxPairMarket(std::move(d));
    }

    FxPairMarket FxPairMarket::withQuotes(FxVolQuotes quotes) const {
        Data d = *data_;
        d.quotes = std::move(quotes);
        return FxPairMarket(std::move(d));
    }

    FxPairMarket FxPairMarket::withEvents(std::vector<FxVolEvent> events) const {
        Data d = *data_;
        d.events = std::move(events);
        return FxPairMarket(std::move(d));
    }

    FxPairMarket FxPairMarket::withValuationTime(Real valuationTime) const {
        Data d = *data_;
        d.valuationTime = valuationTime;
        return FxPairMarket(std::move(d));
    }

    std::vector<Volatility> FxPairMarket::smilePoints(Size pillar) const {
        const std::vector<Real>& deltas = quotes().deltas;
        const Volatility atm = quotes().atms[pillar];
        std::vector<Volatility> points = {atm};
        if (conventions().flyType() == FxRrBfQuotes::SmileStrangle) {
            for (Size j = 0; j < deltas.size(); ++j) {
                const Volatility rr = quotes().riskReversals[pillar][j];
                const Volatility bf = quotes().butterflies[pillar][j];
                points.push_back(atm + bf + rr / 2.0);
                points.push_back(atm + bf - rr / 2.0);
            }
            return points;
        }
        // broker strangles are not points on the smile: read the points off
        // the pillar's calibrated smile
        const auto smile = section(conventions(), pillars()[pillar], atm,
                                   quotes().riskReversals[pillar], quotes().butterflies[pillar]);
        points.front() = smile->atmVol();
        for (Real d : deltas) {
            points.push_back(smile->volByDelta(d, Option::Call));
            points.push_back(smile->volByDelta(-d, Option::Put));
        }
        return points;
    }

    FxVolQuotes
    FxPairMarket::quotesFromPoints(const std::vector<std::vector<Volatility>>& points) const {
        const Size nd = quotes().deltas.size();
        FxVolQuotes result;
        result.tenors = quotes().tenors;
        result.deltas = quotes().deltas;
        result.atms.resize(points.size());
        result.riskReversals.assign(points.size(), std::vector<Volatility>(nd));
        result.butterflies.assign(points.size(), std::vector<Volatility>(nd));
        for (Size i = 0; i < points.size(); ++i) {
            result.atms[i] = points[i][0];
            for (Size j = 0; j < nd; ++j) {
                const Volatility call = points[i][1 + 2 * j], put = points[i][2 + 2 * j];
                result.riskReversals[i][j] = call - put;
                result.butterflies[i][j] = (call + put) / 2.0 - result.atms[i];
            }
        }
        return result;
    }

    FxPairMarket FxPairMarket::smileStrangles() const {
        if (conventions().flyType() == FxRrBfQuotes::SmileStrangle)
            return *this;
        std::vector<std::vector<Volatility>> points;
        for (Size i = 0; i < pillars().size(); ++i)
            points.push_back(smilePoints(i));
        Data d = *data_;
        d.quotes = quotesFromPoints(points);
        d.conventions = conventions().withFlyType(FxRrBfQuotes::SmileStrangle);
        return FxPairMarket(std::move(d));
    }

    FxPairMarket FxPairMarket::rolled(const Date& next) const {
        return rolledTo(next, true);
    }

    FxPairMarket FxPairMarket::decayed(const Date& next) const {
        return rolledTo(next, false);
    }

    FxPairMarket FxPairMarket::rolledTo(const Date& next, bool holdTenors) const {
        QL_REQUIRE(next > asOf(), "the next date must follow the market's");
        // today's market, read on today's date
        FxEvaluationDateScope scope(asOf());
        const FxPairMarket market = smileStrangles();
        const FxPairConventions& conv = market.conventions();
        const std::vector<Date>& pillarsToday = market.pillars();
        const std::vector<Date> pillarsNext =
            fxExpiryDates(next, market.quotes().tenors, conv.settlement());
        const Calendar& cal = conv.settlement().calendar();
        const TradingTimeTermStructure baseToday(asOf(), cal, config().holidayWeight);
        const TradingTimeTermStructure baseNext(next, cal, config().holidayWeight);
        const Actual365Fixed dc;
        const Size n = pillarsToday.size();

        // today's eventless total variance of each smile point at each
        // pillar, and the trading time to it
        std::vector<Time> tau0(n);
        std::vector<std::vector<Real>> eventless(n);
        for (Size i = 0; i < n; ++i) {
            const Time t0 = dc.yearFraction(asOf(), pillarsToday[i]);
            tau0[i] = baseToday.tradingTime(asOf(), pillarsToday[i]);
            const Real events0 =
                fxEventVariance(events(), asOf(), pillarsToday[i], conv.cut(), valuationTime());
            for (Volatility v : market.smilePoints(i)) {
                eventless[i].push_back(v * v * t0 - events0);
                QL_REQUIRE(eventless[i].back() > 0.0,
                           "events before " << pillarsToday[i]
                                            << " carry more variance than the smile");
            }
        }
        // today's eventless variance of smile point k to a trading time:
        // linear in trading time between the pillars, at the first and
        // last pillars' rates outside them, as the surface's ATM variance
        auto todays = [&](Size k, Time tau) {
            if (tau <= tau0.front())
                return eventless.front()[k] * tau / tau0.front();
            if (tau >= tau0.back())
                return eventless.back()[k] * tau / tau0.back();
            const auto i = static_cast<Size>(
                std::upper_bound(tau0.begin(), tau0.end(), tau) - tau0.begin());
            const Real w = (tau - tau0[i - 1]) / (tau0[i] - tau0[i - 1]);
            return eventless[i - 1][k] + w * (eventless[i][k] - eventless[i - 1][k]);
        };
        const Time elapsed = baseToday.tradingTime(asOf(), next);

        std::vector<std::vector<Volatility>> points(n);
        for (Size i = 0; i < n; ++i) {
            const Time t1 = dc.yearFraction(next, pillarsNext[i]);
            const Time tau1 = baseNext.tradingTime(next, pillarsNext[i]);
            const Time tauToday = baseToday.tradingTime(asOf(), pillarsNext[i]);
            const Real events1 =
                fxEventVariance(events(), next, pillarsNext[i], conv.cut(), valuationTime());
            for (Size k = 0; k < eventless[i].size(); ++k) {
                // the tenor's variance per trading time held, or the
                // variance between the fixed dates
                const Real w = holdTenors ? eventless[i][k] / tau0[i] * tau1 :
                                            todays(k, tauToday) - todays(k, elapsed);
                QL_REQUIRE(w > 0.0, "no variance left to " << pillarsNext[i]);
                points[i].push_back(std::sqrt((w + events1) / t1));
            }
        }

        Data d = *market.data_;
        d.asOf = next;
        // the spot rolls along today's forward to the next spot date
        const Date spot0 = conv.settlement().valueDate(asOf());
        const Date spot1 = conv.settlement().valueDate(next);
        d.spot = makeQuoteHandle(
            spot() * (foreignCurve()->discount(spot1) / foreignCurve()->discount(spot0)) /
            (domesticCurve()->discount(spot1) / domesticCurve()->discount(spot0)));
        d.quotes = market.quotesFromPoints(points);
        // today's curves, from the next date: a curve built at a fixed date
        // would otherwise still start today
        d.foreignCurve =
            Handle<YieldTermStructure>(ext::make_shared<ImpliedTermStructure>(d.foreignCurve, next));
        d.domesticCurve = Handle<YieldTermStructure>(
            ext::make_shared<ImpliedTermStructure>(d.domesticCurve, next));
        return FxPairMarket(std::move(d));
    }

}
