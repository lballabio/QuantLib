/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2000, 2001, 2002, 2003 RiskMap srl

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

/*! \file falseposition.hpp
    \brief false-position 1-D solver
*/

#ifndef quantlib_solver1d_falseposition_h
#define quantlib_solver1d_falseposition_h

#include <ql/math/solver1d.hpp>

namespace QuantLib {

    //! False position 1-D solver
    /*! \test the correctness of the returned values is tested by
              checking them against known good results.

        \ingroup solvers
    */
    class FalsePosition : public Solver1D<FalsePosition> {
      public:
        template <class F>
        Real solveImpl(const F& f,
                       Real xAccuracy) const {

            /* Illinois-modified false position (Dowell & Jarratt, 1971):
               halves the retained endpoint's secant weight whenever the same
               side is updated on consecutive iterations so the bracket cannot
               stagnate, and stops only once f(root_) == 0 or the certified
               bracket width |xh - xl| < xAccuracy.
            */

            Real wfl, wfh, xl, xh;
            // Identify the limits so that xl corresponds to the low side
            if (fxMin_ < 0.0) {
                xl = xMin_;
                wfl = fxMin_;
                xh = xMax_;
                wfh = fxMax_;
            } else {
                xl = xMax_;
                wfl = fxMax_;
                xh = xMin_;
                wfh = fxMin_;
            }

            int side = 0;
            while (evaluationNumber_ < maxEvaluations_) {
                const Real t = wfl / (wfl - wfh);
                root_ = xl + (xh - xl) * t;
                // Guard against floating-point rounding, overflow, or weight
                // underflow landing on an already-evaluated endpoint.
                if (root_ == xl || root_ == xh || !(t > 0.0 && t < 1.0))
                    root_ = xl + 0.5 * (xh - xl);

                const Real froot = f(root_);
                ++evaluationNumber_;

                if (froot == 0.0)
                    return root_;

                if (froot < 0.0) {
                    xl = root_;
                    wfl = froot;
                    if (side == -1)
                        wfh *= 0.5;
                    side = -1;
                } else {
                    xh = root_;
                    wfh = froot;
                    if (side == 1)
                        wfl *= 0.5;
                    side = 1;
                }

                if (std::fabs(xh - xl) < xAccuracy)
                    return root_;
            }

            QL_FAIL("maximum number of function evaluations ("
                    << maxEvaluations_ << ") exceeded");
        }
    };

}

#endif
