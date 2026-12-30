/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*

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

#include <ql/math/distributions/poissondistribution.hpp>
#include <boost/math/special_functions/gamma.hpp>

namespace QuantLib {

    Real CumulativePoissonDistribution::operator()(BigNatural k) const {
        QL_REQUIRE(mu_ >= 0.0 && std::isfinite(mu_), "mu must be finite and non-negative");

        // Evaluate the lower tail directly. Near one, subtract the small upper tail
        // to avoid losing monotonicity when adjacent probabilities round to the same value.
        const Real shape = Real(k) + 1.0;
        if (shape <= mu_)
            return boost::math::gamma_q(shape, mu_);
        return 1.0 - boost::math::gamma_p(shape, mu_);
    }

}
