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

#include <ql/experimental/volatility/meanpreservingfuturessmilesection.hpp>
#include <ql/math/integrals/gaussianquadratures.hpp>
#include <ql/math/matrixutilities/choleskydecomposition.hpp>
#include <ql/pricingengines/blackformula.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace QuantLib {
    namespace detail {
        struct MeanPreservingFuturesComponent {
            Real probability, mean, stdDev;
        };
    }
    namespace {
        using FuturesFit = MeanPreservingFuturesSmileSection::BaseFit;
        using OpeningQuote = MeanPreservingFuturesSmileSection::CalibrationQuote;
        using FuturesLaw = std::vector<detail::MeanPreservingFuturesComponent>;
        constexpr Size dictionarySize = 17;

        void validateFuturesFit(const FuturesFit& fit) {
            for (Real v : {fit.blackVol, fit.preEventVol, fit.postEventVol, fit.eventIntensity})
                QL_REQUIRE(std::isfinite(v) && v >= 0.0, "invalid volatility or event intensity");
            QL_REQUIRE(std::isfinite(fit.relativeJump) && fit.relativeJump > -1.0,
                       "relative jump must exceed -1");
        }

        void appendLaw(FuturesLaw& output, const FuturesLaw& law, Real mass) {
            if (mass > 0.0)
                for (const auto& c : law)
                    output.push_back({mass * c.probability, c.mean, c.stdDev});
        }

        Real lawPrice(const FuturesLaw& law, Option::Type type, Real strike) {
            Real price = 0.0;
            for (const auto& c : law)
                price += c.probability * blackFormula(type, strike, c.mean, c.stdDev);
            return price;
        }

        FuturesLaw eventLaw(Real f, Time t, const FuturesFit& fit) {
            const Real h = fit.eventIntensity * t, jump = fit.relativeJump;
            if (h == 0.0)
                return {{1.0, f, fit.preEventVol * std::sqrt(t)}};
            // GaussianQuadrature exposes its nodes and weights through non-const accessors.
            static const auto nodes = [] {
                GaussLegendreIntegration integration(64);
                return std::make_pair(integration.x(), integration.weights());
            }();
            FuturesLaw law{{std::exp(-h), f * std::exp(-h * jump), fit.preEventVol * std::sqrt(t)}};
            Real mass = law.front().probability, mean = mass * law.front().mean;
            for (Size i = 0; i < nodes.first.size(); ++i) {
                const Real u = 0.5 * (nodes.first[i] + 1.0);
                const Real p = 0.5 * nodes.second[i] * h * std::exp(-h * u);
                const Real m = f * (1.0 + jump) * std::exp(-h * jump * u);
                const Real s = std::sqrt(t * (u * fit.preEventVol * fit.preEventVol +
                                              (1.0 - u) * fit.postEventVol * fit.postEventVol));
                law.push_back({p, m, s});
                mass += p;
                mean += p * m;
            }
            QL_REQUIRE(std::isfinite(mean) && std::fabs(mass - 1.0) < 1e-11 &&
                           std::fabs(mean / f - 1.0) < 1e-11,
                       "event quadrature lost mass or mean");
            return law;
        }

        // Fit the opening shift from the two central price differences on each axis.
        std::pair<Real, Real> openingCoordinates(Real f,
                                                 Time t,
                                                 const FuturesFit& now,
                                                 const FuturesFit& prior,
                                                 const std::vector<OpeningQuote>& quotes,
                                                 const Array& observed,
                                                 Size calls) {
            Real xx = 0.0, yy = 0.0, xy = 0.0, dx = 0.0, dy = 0.0;
            const Real sqrtT = std::sqrt(t);
            for (Size i = 0; i < quotes.size(); ++i) {
                const auto& q = quotes[i];
                auto price = [&](Real move, Real vol) -> Real {
                    const Real s = sqrtT * vol;
                    return 0.75 * blackFormula(q.type, q.strike, f * move, now.blackVol * s) +
                           0.25 * blackFormula(q.type, q.strike, f * move, prior.blackVol * s);
                };
                const Real residual = observed[i] - price(1.0, 1.0);
                const Real x = 0.5 * (price(1.005, 1.0) - price(0.995, 1.0));
                const Real y = 0.5 * (price(1.0, 1.125) - price(1.0, 0.875));
                const Real w = 0.5 / (q.type == Option::Call ? calls : quotes.size() - calls);
                xx += w * x * x;
                yy += w * y * y;
                xy += w * x * y;
                dx += w * x * residual;
                dy += w * y * residual;
            }
            xx = 1.05 * xx + 1e-12;
            yy = 1.05 * yy + 1e-12;
            const Real det = xx * yy - xy * xy;
            QL_REQUIRE(det > 0.0 && std::isfinite(det), "invalid opening-shift matrix");
            const Real shift = (yy * dx - xy * dy) / det, vol = (xx * dy - xy * dx) / det;
            QL_REQUIRE(std::isfinite(shift) && std::isfinite(vol), "nonfinite opening adjustment");
            return {std::clamp<Real>(shift, -2.0, 2.0), 0.5 * std::clamp<Real>(vol, -2.0, 2.0)};
        }

        // Each pair has conditional mean f. expm1 retains precision for small deviations.
        std::array<FuturesLaw, dictionarySize> futuresDictionary(const FuturesLaw& flat,
                                                                 Real width) {
            std::array<FuturesLaw, dictionarySize> laws;
            constexpr std::array<double, 4> distances = {0.35, 1.0, 2.0, 4.0};
            for (const auto& c : flat) {
                const Real f = c.mean, sd = c.stdDev, w = c.probability;
                laws[0].push_back({w, f, width * sd});
                Size j = 1;
                for (Real a : distances) {
                    for (Real b : distances) {
                        if (sd == 0.0) {
                            laws[j].push_back({w, f, 0.0});
                        } else {
                            const Real down = -std::expm1(-a * sd), up = std::expm1(b * sd);
                            const Real low = f * std::exp(-a * sd), high = f * std::exp(b * sd);
                            QL_REQUIRE(low > 0.0 && std::isfinite(high) && std::isfinite(up) &&
                                           down + up > 0.0,
                                       "wing displacements out of range");
                            laws[j].push_back({w * (up / (up + down)), low, width * sd});
                            laws[j].push_back({w * (down / (up + down)), high, width * sd});
                        }
                        ++j;
                    }
                }
            }
            return laws;
        }

        // Strictly convex quadratic on sum(z)<=1 and z>=0. The last vertex is unused
        // mixture mass. Solve on the affine hull of the current face, then check KKT.
        Array solveFuturesMixture(const Matrix& h, const Array& b) {
            const Size slack = b.size() - 1;
            Array z(b.size(), 0.0);
            z[slack] = 1.0;
            std::vector<Size> face{slack};
            Real scale = 1.0;
            for (Size i = 0; i < slack; ++i)
                scale = std::max<Real>({scale, h[i][i], std::fabs(b[i])});
            const Real tolerance = 256.0 * QL_EPSILON * scale;
            for (Size step = 0; step < 8 * b.size() * b.size(); ++step) {
                const Size pivot = face.back(), n = face.size() - 1;
                Array trial(b.size(), 0.0);
                trial[pivot] = 1.0;
                if (n != 0) {
                    Matrix reduced(n, n);
                    Array rhs(n);
                    for (Size i = 0; i < n; ++i) {
                        const Size p = face[i];
                        rhs[i] = b[p] - b[pivot] - h[p][pivot] + h[pivot][pivot];
                        for (Size j = 0; j <= i; ++j) {
                            const Size q = face[j];
                            reduced[j][i] = reduced[i][j] =
                                h[p][q] - h[p][pivot] - h[pivot][q] + h[pivot][pivot];
                        }
                    }
                    const Array solution = CholeskySolveFor(CholeskyDecomposition(reduced), rhs);
                    for (Size i = 0; i < n; ++i) {
                        trial[face[i]] = solution[i];
                        trial[pivot] -= solution[i];
                    }
                }
                Real alpha = 1.0;
                Size blocking = face.size();
                for (Size i = 0; i < face.size(); ++i) {
                    const Size j = face[i];
                    if (trial[j] < 0.0) {
                        const Real limit = z[j] / (z[j] - trial[j]);
                        if (limit <= alpha) {
                            alpha = limit;
                            blocking = i;
                        }
                    }
                }
                if (blocking < face.size()) {
                    z += alpha * (trial - z);
                    z[face[blocking]] = 0.0;
                    face.erase(face.begin() + blocking);
                    continue;
                }
                z = trial;
                const Array gradient = h * z - b;
                Size entering = pivot;
                for (Size j = 0; j < b.size(); ++j)
                    if (std::find(face.begin(), face.end(), j) == face.end() &&
                        gradient[j] < gradient[entering])
                        entering = j;
                if (gradient[pivot] - gradient[entering] <= tolerance)
                    return z;
                face.push_back(entering);
            }
            QL_FAIL("mean-preserving mixture calibration did not converge");
        }

        Array fitFuturesWeights(const FuturesLaw& flat,
                                const FuturesLaw& event,
                                const std::array<FuturesLaw, dictionarySize>& bank,
                                const std::vector<OpeningQuote>& quotes,
                                const Array& observed,
                                Real forward,
                                Real unit,
                                Real itmWeight,
                                Real ridge) {
            const Size n = dictionarySize;
            Matrix h(n + 1, n + 1, 0.0);
            Array b(n + 1, 0.0), reliability(quotes.size()), x(n);
            Real callWeight = 0.0, putWeight = 0.0;
            for (Size i = 0; i < quotes.size(); ++i) {
                const auto& q = quotes[i];
                const bool call = q.type == Option::Call;
                const bool itm = call ? q.strike < forward : q.strike > forward;
                reliability[i] = itm ? itmWeight : 1.0;
                (call ? callWeight : putWeight) += reliability[i];
            }
            for (Size i = 0; i < quotes.size(); ++i) {
                const auto& q = quotes[i];
                const Real w =
                    0.5 * reliability[i] / (q.type == Option::Call ? callWeight : putWeight);
                const Real e = lawPrice(event, q.type, q.strike);
                const Real base = 0.5 * (lawPrice(flat, q.type, q.strike) + e);
                const Real y = (observed[i] - base) / unit;
                for (Size j = 0; j < n; ++j) {
                    x[j] = 0.5 * (lawPrice(bank[j], q.type, q.strike) - e) / unit;
                    b[j] += w * x[j] * y;
                    for (Size k = 0; k <= j; ++k)
                        h[j][k] += w * x[j] * x[k];
                }
            }
            for (Size j = 0; j < n; ++j) {
                h[j][j] += ridge;
                for (Size k = 0; k < j; ++k)
                    h[k][j] = h[j][k];
            }
            return solveFuturesMixture(h, b);
        }
    }

    struct MeanPreservingFuturesSmileSection::Distribution {
        Real forward;
        FuturesLaw terms;
    };

    MeanPreservingFuturesSmileSection::MeanPreservingFuturesSmileSection(
        Time t,
        Handle<Quote> openingFuture,
        const BaseFit& current,
        std::vector<CalibrationQuote> calibrationQuotes,
        const FitSettings& settings,
        std::optional<BaseFit> previous)
    : SmileSection(t), openingFuture_(std::move(openingFuture)), current_(current),
      previous_(previous.value_or(current)), quotes_(std::move(calibrationQuotes)),
      settings_(settings) {
        QL_REQUIRE(t > 0.0 && std::isfinite(t), "exercise time must be finite and positive");
        validateFuturesFit(current_);
        validateFuturesFit(previous_);
        QL_REQUIRE(settings.width > 0.0 && std::isfinite(settings.width) &&
                       settings.inTheMoneyWeight > 0.0 &&
                       std::isfinite(settings.inTheMoneyWeight) && settings.ridge > 0.0 &&
                       std::isfinite(settings.ridge) && settings.fraction >= 0.0 &&
                       settings.fraction <= 1.0,
                   "invalid mean-preserving smile fit settings");
        Size calls = 0;
        for (const auto& q : quotes_) {
            QL_REQUIRE(q.type == Option::Call || q.type == Option::Put, "invalid option type");
            QL_REQUIRE(q.strike > 0.0 && std::isfinite(q.strike), "invalid calibration strike");
            if (q.type == Option::Call)
                ++calls;
            registerWith(q.price);
        }
        QL_REQUIRE(calls > 0 && calls < quotes_.size(), "calibration needs both calls and puts");
        registerWith(openingFuture_);
    }

    void MeanPreservingFuturesSmileSection::performCalculations() const {
        QL_REQUIRE(!openingFuture_.empty() && openingFuture_->isValid(), "missing futures quote");
        const Real f = openingFuture_->value(), t = exerciseTime(), sqrtT = std::sqrt(t);
        QL_REQUIRE(f > 0.0 && std::isfinite(f),
                   "opening futures price must be finite and positive");
        Array observed(quotes_.size());
        Size calls = 0;
        for (Size i = 0; i < quotes_.size(); ++i) {
            const auto& q = quotes_[i];
            QL_REQUIRE(!q.price.empty() && q.price->isValid(), "missing calibration premium");
            observed[i] = q.price->value();
            QL_REQUIRE(observed[i] >= 0.0 && std::isfinite(observed[i]), "invalid premium");
            if (q.type == Option::Call)
                ++calls;
        }
        const auto [shift, vol] =
            openingCoordinates(f, t, current_, previous_, quotes_, observed, calls);
        const Real forward = f * (1.0 + 0.005 * shift);
        const int ix = std::min(3, static_cast<int>(shift + 2)),
                  iy = std::min(3, static_cast<int>(vol + 2));
        const Real dx = shift + 2 - ix, dy = vol + 2 - iy;
        FuturesLaw flat, event;
        const std::array<FuturesFit, 2> fits = {current_, previous_};
        const std::array<FuturesLaw, 2> eventBase = {eventLaw(f, t, current_),
                                                     eventLaw(f, t, previous_)};
        for (int i = 0; i <= 1; ++i) {
            for (int j = 0; j <= 1; ++j) {
                const Real node = (i == 0 ? 1.0 - dx : dx) * (j == 0 ? 1.0 - dy : dy);
                if (node == 0.0)
                    continue;
                const Real move = 1.0 + 0.005 * (ix + i - 2), scale = 1.0 + 0.125 * (iy + j - 2);
                for (Size p = 0; p < 2; ++p) {
                    const Real w = node * (p == 0 ? 0.75 : 0.25);
                    flat.push_back({w, f * move, fits[p].blackVol * sqrtT * scale});
                    for (const auto& c : eventBase[p])
                        event.push_back({w * c.probability, c.mean * move, c.stdDev * scale});
                }
            }
        }
        auto result = ext::make_shared<Distribution>();
        result->forward = forward;
        appendLaw(result->terms, flat, 0.5);
        if (settings_.fraction == 0.0) {
            appendLaw(result->terms, event, 0.5);
        } else {
            const auto bank = futuresDictionary(flat, settings_.width);
            const Real unit = std::max<Real>(1.0, 0.05 * f * current_.blackVol * sqrtT);
            const Array z = fitFuturesWeights(flat, event, bank, quotes_, observed, forward, unit,
                                              settings_.inTheMoneyWeight, settings_.ridge);
            const Real mass = 0.5 * settings_.fraction;
            appendLaw(result->terms, event, 0.5 - mass * (1.0 - z[dictionarySize]));
            for (Size j = 0; j < dictionarySize; ++j)
                appendLaw(result->terms, bank[j], mass * z[j]);
        }
        distribution_ = std::move(result);
    }

    const MeanPreservingFuturesSmileSection::Distribution&
    MeanPreservingFuturesSmileSection::fittedDistribution() const {
        calculate();
        QL_REQUIRE(distribution_, "smile was frozen before its first calibration");
        return *distribution_;
    }

    Real MeanPreservingFuturesSmileSection::atmLevel() const {
        return fittedDistribution().forward;
    }

    Real MeanPreservingFuturesSmileSection::optionPrice(Rate strike,
                                                        Option::Type type,
                                                        Real discount) const {
        QL_REQUIRE(strike >= 0.0 && std::isfinite(strike), "invalid strike");
        QL_REQUIRE(type == Option::Call || type == Option::Put, "invalid option type");
        QL_REQUIRE(discount > 0.0 && std::isfinite(discount), "invalid discount factor");
        const auto& law = fittedDistribution();
        if (strike == 0.0)
            return type == Option::Call ? Real(discount * law.forward) : Real(0.0);
        return discount * lawPrice(law.terms, type, strike);
    }

    Volatility MeanPreservingFuturesSmileSection::volatilityImpl(Rate strike) const {
        QL_REQUIRE(strike > 0.0, "implied Black volatility needs a strictly positive strike");
        const Real f = atmLevel();
        const Option::Type type = strike < f ? Option::Put : Option::Call;
        const Real premium = optionPrice(strike, type);
        if (premium == 0.0)
            return 0.0;
        return blackFormulaImpliedStdDev(type, strike, f, premium, 1.0, 0.0, Null<Real>(), 1e-12,
                                         250) /
               std::sqrt(exerciseTime());
    }
}
