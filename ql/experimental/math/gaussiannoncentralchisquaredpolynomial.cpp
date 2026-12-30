/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2016 Klaus Spanderen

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


#include <ql/errors.hpp>
#include <ql/experimental/math/gaussiannoncentralchisquaredpolynomial.hpp>
#include <boost/math/distributions/non_central_chi_squared.hpp>
#include <vector>

namespace QuantLib {

    GaussNonCentralChiSquaredPolynomial::GaussNonCentralChiSquaredPolynomial(
        Real nu, Real lambda)
    : nu_(nu), lambda_(lambda) {
        QL_REQUIRE(nu > 0.0, "degrees of freedom must be positive");
        QL_REQUIRE(lambda >= 0.0, "non-centrality parameter must be non-negative");
    }

    Real GaussNonCentralChiSquaredPolynomial::moment(Size i) const {
        std::vector<Real> m(i + 1, 0.0);
        m[0] = 1.0;

        for (Size n = 1; n <= i; ++n) {
            Real sum = 0.0;
            Real c = 1.0;
            for (Size k = 1; k <= n; ++k) {
                sum += c * (nu_ + k * lambda_) * m[n - k];
                c *= 2.0 * (n - k);
            }
            m[n] = sum;
        }

        return m[i];
    }

    Real GaussNonCentralChiSquaredPolynomial::w(Real x) const {
        return boost::math::pdf(
            boost::math::non_central_chi_squared_distribution<Real>(nu_, lambda_),
            x);
    }

}
