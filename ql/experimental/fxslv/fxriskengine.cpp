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

#include <ql/experimental/fxslv/fxriskengine.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/settings.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace QuantLib {

    namespace {

        // the evaluation date set to a market's date, and restored
        class EvaluationDateScope {
          public:
            explicit EvaluationDateScope(const Date& date)
            : saved_(Settings::instance().evaluationDate()), changed_(date != saved_) {
                if (changed_)
                    Settings::instance().evaluationDate() = date;
            }
            ~EvaluationDateScope() {
                if (changed_)
                    Settings::instance().evaluationDate() = saved_;
            }
            EvaluationDateScope(const EvaluationDateScope&) = delete;
            EvaluationDateScope& operator=(const EvaluationDateScope&) = delete;

          private:
            Date saved_;
            bool changed_;
        };

        // the Black inputs in log coordinates: ln F, total vol, ln B_d
        typedef std::array<Real, 3> Inputs;

        Inputs inputs(const FxPairMarket& market, const FxBlackTerms& terms) {
            const FxBlackInputs x = fxBlackInputs(market, terms.expiry, terms.strike);
            return {std::log(x.forward), x.totalVol, std::log(x.discount)};
        }

        // value, gradient and Hessian of N B_d Black(F, K, rho) in the inputs
        struct BlackJet {
            Real value;
            Inputs gradient;
            std::array<Inputs, 3> hessian;
        };

        BlackJet blackJet(const FxBlackTerms& terms, const Inputs& x) {
            const Real phi = terms.type == Option::Call ? 1.0 : -1.0;
            const Real F = std::exp(x[0]), rho = x[1], K = terms.strike;
            const Real scale = terms.notional * std::exp(x[2]);
            QL_REQUIRE(rho > 0.0, "a positive total vol is needed, got " << rho);
            const Real d1 = (x[0] - std::log(K)) / rho + 0.5 * rho, d2 = d1 - rho;
            const CumulativeNormalDistribution N;
            const Real n = N.derivative(d1);
            const Real B = phi * (F * N(phi * d1) - K * N(phi * d2));
            const Real Bf = phi * F * N(phi * d1);
            const Real Br = F * n;
            const Real Bff = Bf + F * n / rho;
            const Real Brr = F * n * d1 * d2 / rho;
            const Real Bfr = -F * n * d2 / rho;
            BlackJet jet;
            jet.value = scale * B;
            // d/dp multiplies by one: the p derivatives repeat the others
            jet.gradient = {scale * Bf, scale * Br, scale * B};
            jet.hessian[0] = {scale * Bff, scale * Bfr, scale * Bf};
            jet.hessian[1] = {scale * Bfr, scale * Brr, scale * Br};
            jet.hessian[2] = {scale * Bf, scale * Br, scale * B};
            return jet;
        }

        Real dot(const Inputs& a, const Inputs& b) {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        Real quadratic(const std::array<Inputs, 3>& H, const Inputs& a, const Inputs& b) {
            Real s = 0.0;
            for (Size k = 0; k < 3; ++k)
                for (Size l = 0; l < 3; ++l)
                    s += a[k] * H[k][l] * b[l];
            return s;
        }

    }

    Size FxSensitivities::find(const std::string& name) const {
        for (Size i = 0; i < names.size(); ++i)
            if (names[i] == name)
                return i;
        return Null<Size>();
    }

    FxRiskEngine::FxRiskEngine(FxPairMarket market,
                               std::vector<ext::shared_ptr<FxMarketChange>> changes,
                               Method method)
    : market_(std::move(market)), changes_(std::move(changes)), method_(method) {
        for (const auto& c : changes_)
            QL_REQUIRE(c != nullptr, "null market change");
    }

    std::vector<std::string> FxRiskEngine::names() const {
        std::vector<std::string> result;
        result.reserve(changes_.size());
        for (const auto& c : changes_)
            result.push_back(c->name());
        return result;
    }

    const FxPairMarket& FxRiskEngine::changed(Size i, int si, Size j, int sj) const {
        const auto key = std::make_tuple(i, si, j, sj);
        auto found = markets_.find(key);
        if (found != markets_.end())
            return found->second;
        FxPairMarket m = j == Null<Size>() ?
                             changes_[i]->applied(market_, si * changes_[i]->step()) :
                             changes_[j]->applied(changed(i, si), sj * changes_[j]->step());
        return markets_.emplace(key, std::move(m)).first->second;
    }

    Real FxRiskEngine::finiteChange(const FxPositionPricer& pricer, Size i, Real value) const {
        // built, and priced, on its own date, which a market on today's
        // date tells: a finite change is applied once to learn it
        const auto key = std::make_tuple(i, 1, Null<Size>(), 0);
        auto found = markets_.find(key);
        if (found == markets_.end()) {
            const Date date = changes_[i]->applied(market_, changes_[i]->step()).asOf();
            EvaluationDateScope scope(date);
            found = markets_.emplace(key, changes_[i]->applied(market_, changes_[i]->step())).first;
        }
        EvaluationDateScope scope(found->second.asOf());
        return pricer.value(found->second) - value;
    }

    FxSensitivities
    FxRiskEngine::sensitivities(const FxPositionPricer& pricer,
                                const std::vector<std::pair<Size, Size>>& crossTerms) const {
        QL_REQUIRE(Settings::instance().evaluationDate() == market_.asOf(),
                   "the evaluation date (" << Settings::instance().evaluationDate()
                                           << ") must be the market's date (" << market_.asOf()
                                           << ")");
        const Size n = changes_.size();
        for (const auto& p : crossTerms) {
            QL_REQUIRE(p.first < n && p.second < n, "cross term (" << p.first << ", " << p.second
                                                                   << ") out of range: " << n
                                                                   << " changes");
            QL_REQUIRE(p.first != p.second,
                       "cross term (" << p.first << ", " << p.first << ") is a diagonal one");
            QL_REQUIRE(changes_[p.first]->isDifferentiable() &&
                           changes_[p.second]->isDifferentiable(),
                       "no cross term with a finite change: " << changes_[p.first]->name() << ", "
                                                              << changes_[p.second]->name());
        }
        // each ordered pair once
        const std::set<std::pair<Size, Size>> pairs(crossTerms.begin(), crossTerms.end());
        const std::vector<std::pair<Size, Size>> cross(pairs.begin(), pairs.end());

        FxSensitivities result;
        result.names = names();
        result.first = Array(n, Null<Real>());
        result.second = Matrix(n, n, Null<Real>());

        const std::vector<FxBlackTerms> terms = pricer.blackTerms();
        QL_REQUIRE(method_ != Analytic || !terms.empty(),
                   "the analytic method needs a position priced with Black");
        if (method_ != Bumped && !terms.empty())
            analytic(terms, cross, result);
        else
            bumped(pricer, cross, result);

        for (Size i = 0; i < n; ++i)
            if (!changes_[i]->isDifferentiable())
                result.first[i] = finiteChange(pricer, i, result.value);
        return result;
    }

    void FxRiskEngine::bumped(const FxPositionPricer& pricer,
                              const std::vector<std::pair<Size, Size>>& crossTerms,
                              FxSensitivities& result) const {
        const Real v = pricer.value(market_);
        result.value = v;
        for (Size i = 0; i < changes_.size(); ++i) {
            if (!changes_[i]->isDifferentiable())
                continue;
            const Real h = changes_[i]->step();
            const Real up = pricer.value(changed(i, +1)), down = pricer.value(changed(i, -1));
            result.first[i] = (up - down) / (2.0 * h);
            result.second[i][i] = (up - 2.0 * v + down) / (h * h);
        }
        for (const auto& p : crossTerms) {
            // along i, on the markets moved first by j
            const Size i = p.first, j = p.second;
            const Real hi = changes_[i]->step(), hj = changes_[j]->step();
            result.second[i][j] =
                (pricer.value(changed(j, +1, i, +1)) - pricer.value(changed(j, -1, i, +1)) -
                 pricer.value(changed(j, +1, i, -1)) + pricer.value(changed(j, -1, i, -1))) /
                (4.0 * hi * hj);
        }
    }

    void FxRiskEngine::analytic(const std::vector<FxBlackTerms>& terms,
                                const std::vector<std::pair<Size, Size>>& crossTerms,
                                FxSensitivities& result) const {
        const Size n = changes_.size();
        result.value = 0.0;
        for (Size i = 0; i < n; ++i)
            if (changes_[i]->isDifferentiable())
                result.first[i] = result.second[i][i] = 0.0;
        for (const auto& p : crossTerms)
            result.second[p.first][p.second] = 0.0;

        for (const FxBlackTerms& t : terms) {
            const Inputs x0 = inputs(market_, t);
            const BlackJet jet = blackJet(t, x0);
            result.value += jet.value;
            // the inputs' derivatives along each change, by central
            // differences over the changed markets
            std::vector<Inputs> J(n);
            for (Size i = 0; i < n; ++i) {
                if (!changes_[i]->isDifferentiable())
                    continue;
                const Real h = changes_[i]->step();
                const Inputs up = inputs(changed(i, +1), t), down = inputs(changed(i, -1), t);
                Inputs H;
                for (Size k = 0; k < 3; ++k) {
                    J[i][k] = (up[k] - down[k]) / (2.0 * h);
                    H[k] = (up[k] - 2.0 * x0[k] + down[k]) / (h * h);
                }
                result.first[i] += dot(jet.gradient, J[i]);
                result.second[i][i] += quadratic(jet.hessian, J[i], J[i]) + dot(jet.gradient, H);
            }
            for (const auto& p : crossTerms) {
                // along i, on the markets moved first by j
                const Size i = p.first, j = p.second;
                const Real hi = changes_[i]->step(), hj = changes_[j]->step();
                const Inputs pp = inputs(changed(j, +1, i, +1), t),
                             mp = inputs(changed(j, -1, i, +1), t),
                             pm = inputs(changed(j, +1, i, -1), t),
                             mm = inputs(changed(j, -1, i, -1), t);
                Inputs H;
                for (Size k = 0; k < 3; ++k)
                    H[k] = (pp[k] - mp[k] - pm[k] + mm[k]) / (4.0 * hi * hj);
                result.second[i][j] += quadratic(jet.hessian, J[i], J[j]) + dot(jet.gradient, H);
            }
        }
    }

}
