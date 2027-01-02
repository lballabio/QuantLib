/* -*- mode: c++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

/*
 Copyright (C) 2005, 2016 Klaus Spanderen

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

#include "toplevelfixture.hpp"
#include "utilities.hpp"
#include <ql/types.hpp>
#include <ql/math/matrix.hpp>
#include <ql/math/randomnumbers/mt19937uniformrng.hpp>
#include <ql/math/distributions/normaldistribution.hpp>
#include <ql/math/integrals/gaussianquadratures.hpp>
#include <ql/math/integrals/momentbasedgaussianpolynomial.hpp>
#include <ql/math/integrals/gausslaguerrecosinepolynomial.hpp>
#include <ql/experimental/math/gaussiannoncentralchisquaredpolynomial.hpp>
#include <ql/methods/montecarlo/lsmbasissystem.hpp>

#include <boost/math/distributions/non_central_chi_squared.hpp>

#include <cmath>

#ifndef TEST_BOOST_MULTIPRECISION_GAUSSIAN_QUADRATURE
//#define TEST_BOOST_MULTIPRECISION_GAUSSIAN_QUADRATURE
#endif

#ifdef TEST_BOOST_MULTIPRECISION_GAUSSIAN_QUADRATURE
    #if BOOST_VERSION < 105300
        #error This boost version is too old to support boost multi precision
    #endif

    #include <boost/multiprecision/cpp_dec_float.hpp>
#endif

using namespace QuantLib;
using namespace boost::unit_test_framework;

BOOST_FIXTURE_TEST_SUITE(QuantLibTests, TopLevelFixture)

BOOST_AUTO_TEST_SUITE(GaussianQuadraturesTests)

template <class T>
void testSingle(const T& I, const std::string& tag,
                const boost::function<Real(Real)>& f, Real expected) {
    Real calculated = I(f);
    if (std::fabs(calculated-expected) > 1.0e-4) {
        BOOST_ERROR("integrating" << tag << "\n"
                    << "    calculated: " << calculated << "\n"
                    << "    expected:   " << expected);
    }
}

// test functions

Real inv_exp(Real x) {
    return std::exp(-x);
}

Real x_inv_exp(Real x) {
    return x*std::exp(-x);
}

Real x_normaldistribution(Real x) {
    return x*NormalDistribution()(x);
}

Real x_x_normaldistribution(Real x) {
    return x*x*NormalDistribution()(x);
}

Real inv_cosh(Real x) {
    return 1/std::cosh(x);
}

Real x_inv_cosh(Real x) {
    return x/std::cosh(x);
}

Real x_x_nonCentralChiSquared(Real x) {
    return x * x * boost::math::pdf(
            boost::math::non_central_chi_squared_distribution<Real>(4.0,1.0),x);
}

Real x_sin_exp_nonCentralChiSquared(Real x) {
    return x * std::sin(0.1*x) * std::exp(0.3*x) * boost::math::pdf(
            boost::math::non_central_chi_squared_distribution<Real>(1.0,1.0),x);
}

template <class T>
void testSingleJacobi(const T& I) {
    testSingle(I, "f(x) = 1",
               [](Real x) -> Real { return 1.0; }, 2.0);
    testSingle(I, "f(x) = x",
               [](Real x) -> Real { return x; }, 0.0);
    testSingle(I, "f(x) = x^2",
               [](Real x) -> Real{ return x * x; }, 2/3.);
    testSingle(I, "f(x) = sin(x)",
               [](Real x) -> Real { return std::sin(x); }, 0.0);
    testSingle(I, "f(x) = cos(x)",
               [](Real x) -> Real { return std::cos(x); },
               std::sin(1.0)-std::sin(-1.0));
    testSingle(I, "f(x) = Gaussian(x)",
               NormalDistribution(),
               CumulativeNormalDistribution()(1.0)
               -CumulativeNormalDistribution()(-1.0));
}

template <class T>
void testSingleLaguerre(const T& I) {
    testSingle(I, "f(x) = exp(-x)",
               inv_exp, 1.0);
    testSingle(I, "f(x) = x*exp(-x)",
               x_inv_exp, 1.0);
    testSingle(I, "f(x) = Gaussian(x)",
               NormalDistribution(), 0.5);
}

void testSingleTabulated(const boost::function<Real(Real)>& f,
                         const std::string& tag,
                         Real expected, Real tolerance) {
    const Size order[] = { 6, 7, 12, 20 };
    TabulatedGaussLegendre quad;
    for (unsigned long i : order) {
        quad.order(i);
        Real realised = quad(f);
        if (std::fabs(realised-expected) > tolerance) {
            BOOST_ERROR(" integrating " << tag << "\n"
                        << "    order " << i << "\n"
                        << "    realised: " << realised << "\n"
                        << "    expected: " << expected);
        }
    }
}

template <class mp_float>
class MomentBasedGaussLaguerrePolynomial
    : public MomentBasedGaussianPolynomial<mp_float> {
  public:
    mp_float moment(Size i) const override {
        if (i == 0)
            return mp_float(1.0);
        else
            return mp_float(i)*moment(i-1);
    }

    Real w(Real x) const override { return std::exp(-x); }
};


BOOST_AUTO_TEST_CASE(testJacobi) {
    BOOST_TEST_MESSAGE("Testing Gauss-Jacobi integration...");

    testSingleJacobi(GaussLegendreIntegration(16));
    testSingleJacobi(GaussChebyshevIntegration(130));
    testSingleJacobi(GaussChebyshev2ndIntegration(130));
    testSingleJacobi(GaussGegenbauerIntegration(50,0.55));
}

BOOST_AUTO_TEST_CASE(testJacobiRemovableSingularities) {
    BOOST_TEST_MESSAGE("Testing Gauss-Jacobi recurrence near removable singularities...");

    // Reference values computed with 40-digit arithmetic from the closed forms
    // a_0 = (beta-alpha)/(alpha+beta+2) and
    // b_1 = 4(1+alpha)(1+beta)/((2+alpha+beta)^2 (3+alpha+beta)).
    const Real tol = 1.0e-10; // percentage

    // alpha+beta = -1 makes the general b_1 formula 0/0; this used to throw
    const GaussJacobiPolynomial p1(-0.9999999998999999, -1.0e-10);
    QL_CHECK_CLOSE(p1.beta(1), 2.0000023857267904134e-10, tol);
    BOOST_CHECK_NO_THROW(GaussJacobiIntegration(10, -0.9999999998999999, -1.0e-10));

    // ...and near it, the general formula silently lost accuracy
    const GaussJacobiPolynomial p2(-0.3, -0.6999999999999);
    QL_CHECK_CLOSE(p2.beta(1), 0.42000000000003498257, tol);

    // alpha+beta = 0 makes the general a_0 formula 0/0
    const GaussJacobiPolynomial p3(0.3, -0.30000000000000004);
    QL_CHECK_CLOSE(p3.alpha(0), -0.30000000000000002498, tol);

    const GaussJacobiPolynomial p4(0.3, -0.2999999999999);
    QL_CHECK_CLOSE(p4.alpha(0), -0.29999999999993500477, tol);

    // a_0 is also the first moment of the weight, which the quadrature
    // should reproduce exactly
    const GaussJacobiIntegration I(10, 0.3, -0.30000000000000004);
    const Real firstMoment = I([&](Real x) { return x * p3.w(x); });
    QL_CHECK_CLOSE(firstMoment, p3.mu_0() * -0.30000000000000002498, 1.0e-8);
}

BOOST_AUTO_TEST_CASE(testLaguerre) {
     BOOST_TEST_MESSAGE("Testing Gauss-Laguerre integration...");

     testSingleLaguerre(GaussLaguerreIntegration(16));
     testSingleLaguerre(GaussLaguerreIntegration(150,0.01));

     testSingle(GaussLaguerreIntegration(16, 1.0), "f(x) = x*exp(-x)",
                x_inv_exp, 1.0);
     testSingle(GaussLaguerreIntegration(32, 0.9), "f(x) = x*exp(-x)",
                x_inv_exp, 1.0);
}

BOOST_AUTO_TEST_CASE(testLaguerreLargeOrder) {
     BOOST_TEST_MESSAGE("Testing Gauss-Laguerre integration for large orders...");

     // Beyond n ~ 200 the Laguerre weight function w(x) = x^s*exp(-x) underflows
     // to zero at the largest quadrature node, which used to turn the weight
     // computation into an inf*0 -> NaN (see issue #2776). AnalyticHestonEngine
     // relies on GaussLaguerreIntegration(192) (test-suite/hestonmodel.cpp), just
     // below that threshold, so this also covers orders spanning across it.
     // testSingle's tolerance check does not fire on NaN (any comparison with
     // NaN is false), so finiteness is asserted explicitly here first.
     // Upper bound extended from 232 to 400 (PR review, #2779): the failure
     // is unbounded in n, and independent verification (log-space weights
     // vs. an unmodified build, moments of x^k*exp(-x) for k=0..8, and
     // Gauss-Hermite's analogous underflow) held to ~1e-14 through n = 400.
     for (Size n = 184; n <= 400; n += 8) {
         const GaussLaguerreIntegration quad(n);
         const Real calculated = quad(inv_exp);
         if (!std::isfinite(calculated)) {
             BOOST_ERROR("GaussLaguerreIntegration(" << n << ") returned a "
                         "non-finite result integrating f(x) = exp(-x): "
                         << calculated);
         } else {
             testSingle(quad, "f(x) = exp(-x)", inv_exp, 1.0);
         }
     }
}

BOOST_AUTO_TEST_CASE(testHermite) {
     BOOST_TEST_MESSAGE("Testing Gauss-Hermite integration...");

     testSingle(GaussHermiteIntegration(16), "f(x) = Gaussian(x)",
                NormalDistribution(), 1.0);
     testSingle(GaussHermiteIntegration(16,0.5), "f(x) = x*Gaussian(x)",
                x_normaldistribution, 0.0);
     testSingle(GaussHermiteIntegration(64,0.9), "f(x) = x*x*Gaussian(x)",
                x_x_normaldistribution, 1.0);
}

BOOST_AUTO_TEST_CASE(testHyperbolic) {
     BOOST_TEST_MESSAGE("Testing Gauss hyperbolic integration...");

     testSingle(GaussHyperbolicIntegration(16), "f(x) = 1/cosh(x)",
                inv_cosh, M_PI);
     testSingle(GaussHyperbolicIntegration(16), "f(x) = x/cosh(x)",
                x_inv_cosh, 0.0);
}

BOOST_AUTO_TEST_CASE(testTabulated) {
     BOOST_TEST_MESSAGE("Testing tabulated Gauss-Laguerre integration...");

     testSingleTabulated([](Real x) -> Real { return x; }, "f(x) = x",
                         0.0,       1.0e-13);
     testSingleTabulated([](Real x) -> Real { return x * x; }, "f(x) = x^2",
                         (2.0/3.0), 1.0e-13);
     testSingleTabulated([](Real x) -> Real { return x * x * x; }, "f(x) = x^3",
                         0.0,       1.0e-13);
     testSingleTabulated([](Real x) -> Real { return x * x * x * x; }, "f(x) = x^4",
                         (2.0/5.0), 1.0e-13);
}

BOOST_AUTO_TEST_CASE(testMomentBasedGaussianPolynomial) {
     BOOST_TEST_MESSAGE("Testing moment-based Gaussian polynomials...");

     GaussLaguerrePolynomial g;

     std::vector<ext::shared_ptr<GaussianOrthogonalPolynomial> > ml;
     ml.push_back(
         ext::make_shared<MomentBasedGaussLaguerrePolynomial<Real> >());

#ifdef TEST_BOOST_MULTIPRECISION_GAUSSIAN_QUADRATURE
     ml.push_back(
         ext::make_shared<MomentBasedGaussLaguerrePolynomial<
             boost::multiprecision::number<
                 boost::multiprecision::cpp_dec_float<20> > > >());
#endif

     const Real tol = 1e-12;
     for (auto& k : ml) {

         for (Size i=0; i < 10; ++i) {
             const Real diffAlpha = std::fabs(k->alpha(i) - g.alpha(i));
             const Real diffBeta = std::fabs(k->beta(i) - g.beta(i));

             if (diffAlpha > tol) {
                 BOOST_ERROR("failed to reproduce alpha for Laguerre quadrature"
                             << "\n    calculated: " << k->alpha(i) << "\n    expected  : "
                             << g.alpha(i) << "\n    diff      : " << diffAlpha);
             }
             if (i > 0 && diffBeta > tol) {
                 BOOST_ERROR("failed to reproduce beta for Laguerre quadrature"
                             << "\n    calculated: " << k->beta(i) << "\n    expected  : "
                             << g.beta(i) << "\n    diff      : " << diffBeta);
             }
         }
     }
}

BOOST_AUTO_TEST_CASE(testGaussLaguerreCosinePolynomial) {
    BOOST_TEST_MESSAGE("Testing Gauss-Laguerre-Cosine quadrature...");

    const GaussianQuadrature quadCosine(
            16, GaussLaguerreCosinePolynomial<Real>(0.2));

    testSingle(quadCosine, "f(x) = exp(-x)",
               inv_exp, 1.0);
    testSingle(quadCosine, "f(x) = x*exp(-x)",
               x_inv_exp, 1.0);

    const GaussianQuadrature quadSine(
            16, GaussLaguerreSinePolynomial<Real>(0.2));

    testSingle(quadSine, "f(x) = exp(-x)",
               inv_exp, 1.0);
    testSingle(quadSine, "f(x) = x*exp(-x)",
               x_inv_exp, 1.0);
}

BOOST_AUTO_TEST_CASE(testNonCentralChiSquared) {
    BOOST_TEST_MESSAGE(
        "Testing Gauss non-central chi-squared integration...");

    testSingle(
        GaussianQuadrature(2, GaussNonCentralChiSquaredPolynomial(4.0, 1.0)),
        "f(x) = x^2 * nonCentralChiSquared(4, 1)(x)",
        x_x_nonCentralChiSquared, 37.0);

    testSingle(
        GaussianQuadrature(14, GaussNonCentralChiSquaredPolynomial(1.0, 1.0)),
        "f(x) = x * sin(0.1*x)*exp(0.3*x)*nonCentralChiSquared(1, 1)(x)",
        x_sin_exp_nonCentralChiSquared, 17.408092);
}

BOOST_AUTO_TEST_CASE(testNonCentralChiSquaredSumOfNodes) {
    BOOST_TEST_MESSAGE(
        "Testing Gauss non-central chi-squared sum of nodes...");

    // Walter Gautschi, How and How not to check Gaussian Quadrature Formulae
    // https://www.cs.purdue.edu/homes/wxg/selected_works/section_08/084.pdf

    // Expected results have been calculated with a multi precision library
    // following the description of test #4 in the paper above.
    // Using QuantLib's own determinant function will not work here
    // as it supports only double precision.

    const Real expected[] = {
        47.53491786730293,
        70.6103295419633383,
        98.0593406849441607,
        129.853401537905341,
        165.96963582663912,
        206.389183233992043
    };

    const Real nu=4.0;
    const Real lambda=1.0;
    const GaussNonCentralChiSquaredPolynomial orthPoly(nu, lambda);

    const Real tol = 1e-5;

    for (Size n = 4; n < 10; ++n) {
         const Array x = GaussianQuadrature(n, orthPoly).x();
         const Real calculated = std::accumulate(x.begin(), x.end(), Real(0.0));


         if (std::fabs(calculated - expected[n-4]) > tol) {
             BOOST_ERROR("failed to reproduce rule of sum"
                         << "\n    calculated: " << calculated
                         << "\n    expected:   " << expected[n-4]
                         << "\n    diff    :   " << calculated - expected[n-4]);
         }
    }
}


BOOST_AUTO_TEST_CASE(testMultiDimensionalGaussIntegration) {
    BOOST_TEST_MESSAGE("Testing multi-dimensional Gaussian quadrature...");

    const auto normal = [](const Array& x) -> Real {
        return std::exp(-DotProduct(x, x));
    };

    for (Size n=1; n < 5; ++n) {
        std::vector<Size> ns(n);
        std::iota(ns.begin(), ns.end(), Size(1));

        MultiDimGaussianIntegration quad(
            ns,
            [](const Size n) {
               return ext::make_shared<GaussHermiteIntegration>(n);
            }
        );

        constexpr double tol = 1e4*QL_EPSILON;

        const Real calculated = quad(normal);
        const Real expected = std::sqrt(std::pow(M_PI, Real(n)));
        const Real diff = std::abs(expected-calculated);
        if (diff > tol) {
            BOOST_ERROR("failed to reproduce multi dimensional Gaussian quadrature"
                        << std::setprecision(12)
                        << "\n    calculated: " << calculated
                        << "\n    expected:   " << expected
                        << "\n    diff:       " << diff);
        }
    }

    // testing some Gaussian Integrals
    // https://en.wikipedia.org/wiki/Gaussian_integral
    MersenneTwisterUniformRng rng(1234);
    const std::vector<Size> ns = {20, 28, 16, 22};
    const std::vector<Real> tols = {1e-8, 1e-6, 1e-2, 5e-2};
    for (Size n=1; n < 5; ++n) {
        // create symmetric positive-definite matrix
        Matrix a(n, n);
        for (Size i=0; i < n; ++i)
            for (Size j=0; j < n; ++j)
                a[i][j] = (i==j) ? (i+1) : rng.nextReal();

        const Matrix A = a*transpose(a);
        const Matrix invA = inverse(A);
        const Real det_2piA = std::sqrt(determinant(M_TWOPI*invA));

        const MultiDimGaussianIntegration quad(
            std::vector<Size>(ns.begin(), ns.begin()+n),
            [](const Size n) { return ext::make_shared<GaussHermiteIntegration>(n); }
        );

        const Real calculated = quad(
            [&A](const Array& x) -> Real { return std::exp(-0.5*DotProduct(x, A*x)); }
        );

        const Real expected = det_2piA;
        const Real diff = std::abs(calculated - expected);
        if (diff > tols[n-1]) {
            BOOST_ERROR("failed to reproduce multi dimensional Gaussian quadrature"
                        << "\n    dimensions: " << n
                        << std::setprecision(12)
                        << "\n    calculated: " << calculated
                        << "\n    expected:   " << expected
                        << "\n    diff:       " << diff
                        << "\n    tolerance:  " << tols[n-1]);
        }
    }


    Matrix a(3, 3);
    for (Size i=0; i < 3; ++i)
        for (Size j=0; j < 3; ++j)
            a[i][j] = (i==j) ? (i+1) : rng.nextReal();

    const Matrix A = a*transpose(a);
    const Matrix invA = inverse(A);
    const Real sqrt_det_2piA = std::sqrt(determinant(M_TWOPI*invA));

    const MultiDimGaussianIntegration quadHigh(
        std::vector<Size>({22, 18, 26}),
        [](const Size n) { return ext::make_shared<GaussHermiteIntegration>(n); }
    );
    const MultiDimGaussianIntegration quad2(
        std::vector<Size>(3, 2),
        [](const Size n) { return ext::make_shared<GaussHermiteIntegration>(n); }
    );

    for (Size i=0; i < 3; ++i)
        for (Size j=0; j < 3; ++j) {
            const Real expected = sqrt_det_2piA*invA[i][j];

            Real calculated = quadHigh(
                [&A, i, j](const Array& x) -> Real {
                    return x[i]*x[j]*std::exp(-0.5*DotProduct(x, A*x));
                }
            );

            Real diff = std::abs(calculated - expected);
            Real tol = 1e-4;
            if (diff > tol) {
                BOOST_ERROR("failed to reproduce multi dimensional Gaussian quadrature"
                            << std::setprecision(12)
                            << "\n    calculated: " << calculated
                            << "\n    expected:   " << expected
                            << "\n    diff:       " << diff
                            << "\n    tolerance:  " << tol);
            }

            Matrix inva = inverse(transpose(a));
            calculated = quad2(
                [&inva, i, j](const Array& x) -> Real {
                    const Array f = M_SQRT2*inva*x;
                    return f[i]*f[j]*std::exp(-DotProduct(x, x));
                }
            );

            calculated *= determinant(M_SQRT2*inva);
            diff = std::abs(calculated - expected);
            tol = QL_EPSILON*1e4;
            if (diff > tol) {
                BOOST_ERROR("failed to reproduce multi dimensional Gaussian quadrature"
                            << std::setprecision(12)
                            << "\n    calculated: " << calculated
                            << "\n    expected:   " << expected
                            << "\n    diff:       " << diff
                            << "\n    tolerance:  " << tol);
            }
        }
}



BOOST_AUTO_TEST_CASE(testHighOrderWeightsStayFinite) {
    BOOST_TEST_MESSAGE("Testing quadrature weights at high orders...");

    // At high orders the outermost nodes move far enough into the tail
    // that the weight function underflows, and a single non-finite weight
    // turns the whole integral into NaN.  #2776 covered Gauss-Laguerre;
    // Gauss-Hermite and the hyperbolic quadrature fail the same way.

    // Note the explicit isfinite check: abs(NaN - expected) > tol is false,
    // so a tolerance test on its own would let a NaN through.

    for (Size n: {200, 300, 400, 500}) {
        const GaussLaguerreIntegration laguerre(n);
        const Real l = laguerre([](Real x) { return std::exp(-x); });
        if (!std::isfinite(l) || std::abs(l - 1.0) > 1e-12)
            BOOST_ERROR("failed to reproduce Gauss-Laguerre integral"
                        << std::setprecision(16)
                        << "\n    order:      " << n
                        << "\n    calculated: " << l
                        << "\n    expected:   " << 1.0);

        const GaussHermiteIntegration hermite(n);
        const Real h = hermite([](Real x) { return std::exp(-x*x); });
        if (!std::isfinite(h) || std::abs(h - std::sqrt(M_PI)) > 1e-12)
            BOOST_ERROR("failed to reproduce Gauss-Hermite integral"
                        << std::setprecision(16)
                        << "\n    order:      " << n
                        << "\n    calculated: " << h
                        << "\n    expected:   " << std::sqrt(M_PI));

        const GaussHyperbolicIntegration hyperbolic(n);
        const Real y = hyperbolic([](Real x) { return 1.0/std::cosh(x); });
        if (!std::isfinite(y) || std::abs(y - M_PI) > 1e-12)
            BOOST_ERROR("failed to reproduce Gauss-hyperbolic integral"
                        << std::setprecision(16)
                        << "\n    order:      " << n
                        << "\n    calculated: " << y
                        << "\n    expected:   " << M_PI);
    }
}

BOOST_AUTO_TEST_CASE(testIterativeOrthogonalPolynomialAndLsmBasis) {
    BOOST_TEST_MESSAGE("Testing iterative orthogonal polynomial evaluation and "
                       "LSM basis system equivalence...");

    const GaussLegendrePolynomial legendre;
    const GaussChebyshevPolynomial chebyshev;
    const GaussChebyshev2ndPolynomial chebyshev2nd;
    const GaussLaguerrePolynomial laguerre;
    const GaussHermitePolynomial hermite;
    const GaussHyperbolicPolynomial hyperbolic;

    // Known closed forms for monic Chebyshev polynomials on (-1, 1):
    // GaussChebyshevPolynomial::value(n, x) = 2^(1-n) * T_n(x) for n >= 1,
    // GaussChebyshev2ndPolynomial::value(n, x) = 2^(-n) * U_n(x) for n >= 0.
    for (Size n : {Size(0), Size(1), Size(2), Size(5), Size(24), Size(50)}) {
        for (double theta : {0.31, 1.17, 2.41}) {
            const Real x = Real(std::cos(theta));
            if (n == 0) {
                QL_CHECK_SMALL(value(chebyshev.value(0, x)) - 1.0, 1e-13);
                QL_CHECK_SMALL(value(chebyshev2nd.value(0, x)) - 1.0, 1e-13);
            } else {
                const double scaledT =
                    std::ldexp(value(chebyshev.value(n, x)), static_cast<int>(n - 1));
                const double expectedT = std::cos(static_cast<double>(n) * theta);
                const double scaledU =
                    std::ldexp(value(chebyshev2nd.value(n, x)), static_cast<int>(n));
                const double expectedU =
                    std::sin(static_cast<double>(n + 1) * theta) / std::sin(theta);
                QL_CHECK_SMALL(scaledT - expectedT, 1e-11);
                QL_CHECK_SMALL(scaledU - expectedU, 1e-10);
            }
        }
    }

    // Independent closed-form verification for Laguerre polynomials:
    // L_n(0) = (-1)^n * n! (for standard GaussLaguerrePolynomial normalization)
    {
        double fact = 1.0;
        for (Size n = 0; n <= 12; ++n) {
            if (n > 1)
                fact *= static_cast<double>(n);
            const double expectedAtZero = (n % 2 == 0) ? fact : -fact;
            QL_CHECK_CLOSE(value(laguerre.value(n, Real(0.0))), expectedAtZero, 1e-13);
        }
    }

    // High-order Laguerre evaluation
    // (previously O(2^n) recursive; becomes prohibitively slow at high orders, e.g. n=50)
    // Verify Laguerre(24, x) directly against the iterative recurrence and
    // verify n=50 completes immediately with finite result.
    {
        double p0 = 1.0;
        double p1 = 1.37 - 1.0;
        for (Size k = 2; k <= 24; ++k) {
            const double km1 = static_cast<double>(k - 1);
            const double p2 = (1.37 - (2.0 * km1 + 1.0)) * p1 - (km1 * km1) * p0;
            p0 = p1;
            p1 = p2;
        }
        QL_CHECK_CLOSE(value(laguerre.value(24, Real(1.37))), p1, 1e-11);
        const double highOrderVal = value(laguerre.value(50, Real(1.37)));
        if (!std::isfinite(highOrderVal))
            BOOST_ERROR("high-order GaussLaguerrePolynomial::value(50) is not finite");
    }

    // Verify LsmBasisSystem::pathBasisSystem matches GaussianOrthogonalPolynomial::weightedValue
    // across all polynomial families, orders 0..10, and negative / zero / positive coordinates.
    const Size maxOrder = 10;
    const auto lsmMon = LsmBasisSystem::pathBasisSystem(maxOrder, LsmBasisSystem::Monomial);
    const auto lsmLag = LsmBasisSystem::pathBasisSystem(maxOrder, LsmBasisSystem::Laguerre);
    const auto lsmHer = LsmBasisSystem::pathBasisSystem(maxOrder, LsmBasisSystem::Hermite);
    const auto lsmLeg = LsmBasisSystem::pathBasisSystem(maxOrder, LsmBasisSystem::Legendre);
    const auto lsmCh1 = LsmBasisSystem::pathBasisSystem(maxOrder, LsmBasisSystem::Chebyshev);
    const auto lsmCh2 = LsmBasisSystem::pathBasisSystem(maxOrder, LsmBasisSystem::Chebyshev2nd);
    const auto lsmHyp = LsmBasisSystem::pathBasisSystem(maxOrder, LsmBasisSystem::Hyperbolic);

    const Real testPoints[] = {Real(-0.73), Real(0.0), Real(0.37), Real(1.37)};
    for (Real x : testPoints) {
        for (Size i = 0; i <= maxOrder; ++i) {
            double expectedMon = 1.0;
            for (Size k = 0; k < i; ++k)
                expectedMon *= value(x);
            QL_CHECK_CLOSE(value(lsmMon[i](x)), expectedMon, 1e-12);
            QL_CHECK_CLOSE(value(lsmLag[i](x)), value(laguerre.weightedValue(i, x)), 1e-12);
            QL_CHECK_CLOSE(value(lsmHer[i](x)), value(hermite.weightedValue(i, x)), 1e-12);
            QL_CHECK_CLOSE(value(lsmLeg[i](x)), value(legendre.weightedValue(i, x)), 1e-12);
            QL_CHECK_CLOSE(value(lsmHyp[i](x)), value(hyperbolic.weightedValue(i, x)), 1e-12);
            if (value(x) > -1.0 && value(x) < 1.0) {
                QL_CHECK_CLOSE(value(lsmCh1[i](x)), value(chebyshev.weightedValue(i, x)), 1e-12);
                QL_CHECK_CLOSE(
                    value(lsmCh2[i](x)), value(chebyshev2nd.weightedValue(i, x)), 1e-12);
            }
        }
    }

    // Boundary (x = +/-1) and out-of-domain (|x| > 1) behavior for Chebyshev families:
    // Chebyshev diverges at +/-1 and is NaN outside (-1, 1); Chebyshev2nd vanishes at +/-1
    // and is NaN outside (-1, 1).
    for (Real bx : {Real(-1.0), Real(1.0)}) {
        for (Size i = 0; i <= maxOrder; ++i) {
            const double ch1Val = value(lsmCh1[i](bx));
            const double ch2Val = value(lsmCh2[i](bx));
            if (!std::isinf(ch1Val))
                BOOST_ERROR("expected infinite Chebyshev LSM basis at x = +/-1"
                            << "\n    order: " << i
                            << "\n    x:     " << bx
                            << "\n    got:   " << ch1Val);
            if (ch2Val != 0.0)
                BOOST_ERROR("expected zero Chebyshev2nd LSM basis at x = +/-1"
                            << "\n    order: " << i
                            << "\n    x:     " << bx
                            << "\n    got:   " << ch2Val);
        }
    }
    for (Size i = 0; i <= maxOrder; ++i) {
        const double ch1Out = value(lsmCh1[i](Real(1.37)));
        const double ch2Out = value(lsmCh2[i](Real(1.37)));
        if (!std::isnan(ch1Out))
            BOOST_ERROR("expected NaN Chebyshev LSM basis outside (-1, 1)"
                        << "\n    order: " << i
                        << "\n    got:   " << ch1Out);
        if (!std::isnan(ch2Out))
            BOOST_ERROR("expected NaN Chebyshev2nd LSM basis outside (-1, 1)"
                        << "\n    order: " << i
                        << "\n    got:   " << ch2Out);
    }

    // Also check Monomial order > 8 (binary exponentiation path)
    const auto lsmMonHigh = LsmBasisSystem::pathBasisSystem(13, LsmBasisSystem::Monomial);
    QL_CHECK_CLOSE(value(lsmMonHigh[13](Real(1.15))), std::pow(1.15, 13), 1e-12);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE_END()
