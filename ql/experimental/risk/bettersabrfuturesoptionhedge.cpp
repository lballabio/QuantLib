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

#include <ql/experimental/risk/bettersabrfuturesoptionhedge.hpp>
#include <ql/errors.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace QuantLib {

    namespace {

        struct QuoteHedge {
            Real futures, options, squaredError;
        };

        Real boundedFutures(Real h, Integer direction) {
            return direction * std::clamp<Real>(direction * h, 0.0, 3.0);
        }

        QuoteHedge quoteHedge(const BetterSabrFuturesOptionHedge::Candidate& c, Real penalty) {
            const auto& m = c.moments;
            // Quote uncertainty enters both marginal losses and their common component.
            const Real tt = m.target2 + 0.9 * m.targetQuoteVariance;
            const Real vv = m.option2 + 0.9 * m.optionQuoteVariance;
            const Real tv = m.targetOption - 0.9 * 0.55 * m.commonQuoteCovariance;
            const Real uv = m.futuresOption;
            // Objective: squared cash-flow error plus shrinkage towards the two anchors.
            const Real a = std::max<Real>(m.futures2 + penalty, 1e-9);
            const Real b = std::max<Real>(vv + 0.3 * penalty, 1e-9);
            const Real u = m.targetFutures - penalty * c.futuresAnchor;
            const Real v = tv - 0.3 * penalty * c.optionAnchor;
            Real best = std::numeric_limits<Real>::max(), h = 0.0, q = 0.0;
            auto consider = [&](Real x, Real y) {
                Real objective = a*x*x + b*y*y + 2.0*(u*x + v*y + uv*x*y);
                QL_REQUIRE(std::isfinite(objective), "non-finite hedge objective");
                if (objective < best) {
                    best = objective;
                    h = x;
                    q = y;
                }
            };

            // Check the stationary point and the minimum on each edge of the box.
            Real stationary = (uv*u - a*v) / std::max<Real>(a*b - uv*uv, 1e-8);
            for (Real y : {std::clamp<Real>(stationary, 0.0, 2.0), Real(0.0), Real(2.0)})
                consider(boundedFutures(-(u + uv*y)/a, c.futuresDirection), y);
            for (Real x : {Real(0.0), Real(3*c.futuresDirection)})
                consider(x, std::clamp<Real>(-(v + uv*x)/b, 0.0, 2.0));

            Real error = tt + m.futures2*h*h + vv*q*q
                         + 2.0*(h*m.targetFutures + q*tv + h*q*uv);
            QL_REQUIRE(std::isfinite(error), "non-finite quote hedge risk");
            return {h, q, std::max<Real>(0.0, error)};
        }

        void checkCandidate(const BetterSabrFuturesOptionHedge::Candidate& c, Size size) {
            QL_REQUIRE(c.futuresDirection >= -1 && c.futuresDirection <= 1,
                       "futures direction must be -1, 0 or 1");
            QL_REQUIRE(c.features.size() == size, "feature and coefficient sizes differ");
            QL_REQUIRE(std::isfinite(c.futuresAnchor) && std::isfinite(c.optionAnchor) &&
                           std::isfinite(c.optionDelta),
                       "non-finite hedge anchor or option delta");
            const auto& m = c.moments;
            for (Real x : {c.priorRisk, m.target2, m.futures2, m.option2,
                           m.targetQuoteVariance, m.optionQuoteVariance, m.commonQuoteCovariance})
                QL_REQUIRE(std::isfinite(x) && x >= 0.0, "invalid hedge risk input");
            QL_REQUIRE(std::isfinite(m.targetFutures) && std::isfinite(m.targetOption) &&
                           std::isfinite(m.futuresOption),
                       "non-finite cash-flow cross moment");
        }
    }

    BetterSabrFuturesOptionHedge::Result BetterSabrFuturesOptionHedge::calculate(
        const std::vector<Candidate>& candidates, Size preferredCandidate, Real riskScale,
        const Array& futuresCoefficients, const Array& optionCoefficients) {
        QL_REQUIRE(preferredCandidate < candidates.size(), "no such preferred hedge candidate");
        QL_REQUIRE(futuresCoefficients.size() == optionCoefficients.size(),
                   "futures and option coefficient sizes differ");
        QL_REQUIRE(riskScale > 0.0 && std::isfinite(riskScale*riskScale), "invalid risk scale");

        // Subtract the common minimum from each risk component before combining them.
        std::vector<QuoteHedge> hedges;
        hedges.reserve(candidates.size());
        Real minQuote = std::numeric_limits<Real>::max(), minPrior = minQuote;
        for (const auto& c : candidates) {
            checkCandidate(c, futuresCoefficients.size());
            hedges.push_back(quoteHedge(c, 0.75*riskScale*riskScale));
            minQuote = std::min(minQuote, hedges.back().squaredError);
            minPrior = std::min<Real>(minPrior, c.priorRisk*c.priorRisk);
        }

        Result result{};
        Real best = std::numeric_limits<Real>::max();
        for (Size i = 0; i < candidates.size(); ++i) {
            const auto& c = candidates[i];
            const auto& hedge = hedges[i];
            Real score = (hedge.squaredError - minQuote)
                         + 0.25*(c.priorRisk*c.priorRisk - minPrior);
            if (i != preferredCandidate)
                score += 0.008*riskScale*riskScale;
            QL_REQUIRE(std::isfinite(score), "non-finite hedge selection score");
            Real dq = DotProduct(c.features, optionCoefficients);
            Real dh = DotProduct(c.features, futuresCoefficients);
            QL_REQUIRE(std::isfinite(dq) && std::isfinite(dh), "non-finite regression correction");
            if (i == 0 || score < best) {
                Real q = std::clamp<Real>(c.optionAnchor + dq, 0.0, 2.0);
                Real h = boundedFutures(c.futuresAnchor + dh - c.optionDelta*(q-c.optionAnchor),
                                        c.futuresDirection);
                result = {i, 0.65*h + 0.35*hedge.futures, 0.65*q + 0.35*hedge.options};
                best = score;
            }
        }
        return result;
    }

}
